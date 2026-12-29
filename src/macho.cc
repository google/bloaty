// Copyright 2016 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <algorithm>
#include <cassert>
#include <iostream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "bloaty.h"
#include "dwarf/debug_info.h"
#include "string.h"
#include "third_party/darwin_xnu_macho/mach-o/fat.h"
#include "third_party/darwin_xnu_macho/mach-o/loader.h"
#include "third_party/darwin_xnu_macho/mach-o/nlist.h"
#include "third_party/darwin_xnu_macho/mach-o/reloc.h"
#include "third_party/darwin_xnu_macho/mach/machine.h"
#include "util.h"

using std::string_view;

namespace bloaty {
namespace macho {

static_assert(sizeof(struct nlist) == 12,
              "struct nlist must match 32-bit Mach-O on-disk layout");
static_assert(sizeof(struct nlist_64) == 16,
              "struct nlist_64 must match 64-bit Mach-O on-disk layout");
static_assert(sizeof(union lc_str) == 4,
              "union lc_str must match Mach-O on-disk layout");

// segname (& sectname) may NOT be NULL-terminated,
//   i.e. can use up all 16 chars, e.g. '__gcc_except_tab' (no '\0'!)
//   hence specifying size when constructing std::string
static string_view ArrayToStr(const char* s, size_t maxlen) {
  return string_view(s, strnlen(s, maxlen));
}

uint32_t ReadMagic(string_view data) {
  if (data.size() < sizeof(uint32_t)) {
    THROW("Malformed Mach-O file");
  }
  uint32_t magic;
  memcpy(&magic, data.data(), sizeof(magic));
  return magic;
}

template <class T>
T ReadStruct(string_view data) {
  static_assert(std::is_trivially_copyable_v<T>);
  if (sizeof(T) > data.size()) {
    THROW("Premature EOF reading Mach-O data.");
  }
  T ret;
  memcpy(&ret, data.data(), sizeof(T));
  return ret;
}

template <class T>
T ReadStructAndAdvance(string_view* data) {
  T ret = ReadStruct<T>(*data);
  *data = data->substr(sizeof(T));
  return ret;
}

void MaybeAddOverhead(RangeSink* sink, const char* label, string_view data) {
  if (sink) {
    sink->AddFileRange("macho_overhead", label, data);
  }
}

// ARM64E capability field constants
static constexpr uint32_t ARM64E_SUBTYPE_MASK =
    0x00FFFFFF;  // Low 24 bits: subtype proper

static bool IsArm64eSubtype(uint32_t cpusubtype) {
  uint32_t subtype_proper = cpusubtype & ARM64E_SUBTYPE_MASK;
  return subtype_proper == CPU_SUBTYPE_ARM64E;
}

std::string CpuTypeToString(uint32_t cputype, uint32_t cpusubtype) {
  switch (cputype) {
    case CPU_TYPE_X86_64:
      switch (cpusubtype) {
        case CPU_SUBTYPE_X86_64_H:
          return "x86_64h";
        default:
          return "x86_64";
      }
    case CPU_TYPE_ARM64:
      if (IsArm64eSubtype(cpusubtype)) {
        return "arm64e";
      }
      switch (cpusubtype) {
        case CPU_SUBTYPE_ARM64_V8:
          return "arm64v8";
        default:
          return "arm64";
      }
    case CPU_TYPE_X86:
      return "i386";
    case CPU_TYPE_ARM:
      switch (cpusubtype) {
        case CPU_SUBTYPE_ARM_V6:
          return "armv6";
        case CPU_SUBTYPE_ARM_V7:
          return "armv7";
        case CPU_SUBTYPE_ARM_V7F:
          return "armv7f";
        case CPU_SUBTYPE_ARM_V7S:
          return "armv7s";
        case CPU_SUBTYPE_ARM_V7K:
          return "armv7k";
        case CPU_SUBTYPE_ARM_V8:
          return "armv8";
        default:
          return "arm";
      }
    default:
      return "cpu_" + std::to_string(cputype);
  }
}

struct LoadCommand {
  bool is64bit;
  uint32_t cmd;
  string_view command_data;
  string_view file_data;
};

template <class Struct>
bool Is64Bit() {
  return false;
}

template <>
bool Is64Bit<mach_header_64>() {
  return true;
}

template <class Struct, class Func>
void ParseMachOHeaderImpl(string_view macho_data, RangeSink* overhead_sink,
                          Func&& loadcmd_func) {
  string_view header_data = macho_data;
  auto header = ReadStructAndAdvance<Struct>(&header_data);
  MaybeAddOverhead(overhead_sink, "[Mach-O Headers]",
                   macho_data.substr(0, sizeof(Struct)));
  uint32_t ncmds = header.ncmds;

  for (uint32_t i = 0; i < ncmds; i++) {
    auto command = ReadStruct<load_command>(header_data);

    // Validate load command size to prevent hangs or buffer overruns
    if (command.cmdsize == 0) {
      THROW("Mach-O load command had zero size.");
    }
    if (command.cmdsize < sizeof(load_command)) {
      THROW("Mach-O load command size smaller than minimum.");
    }
    if (command.cmdsize > header_data.size()) {
      THROW("Mach-O load command size exceeds remaining header data.");
    }

    LoadCommand data;
    data.is64bit = Is64Bit<Struct>();
    data.cmd = command.cmd;
    data.command_data = StrictSubstr(header_data, 0, command.cmdsize);
    data.file_data = macho_data;
    std::forward<Func>(loadcmd_func)(data);

    MaybeAddOverhead(overhead_sink, "[Mach-O Headers]", data.command_data);
    header_data = header_data.substr(command.cmdsize);
  }
}

template <class Func>
void ParseMachOHeader(string_view macho_file, RangeSink* overhead_sink,
                      Func&& loadcmd_func) {
  uint32_t magic = ReadMagic(macho_file);
  switch (magic) {
    case MH_MAGIC:
      // We don't expect to see many 32-bit binaries out in the wild.
      // Apple is aggressively phasing out support for 32-bit binaries:
      //   https://www.macrumors.com/2017/06/06/apple-to-phase-out-32-bit-mac-apps/
      //
      // Still, you can build 32-bit binaries as of this writing, and
      // there are existing 32-bit binaries floating around, so we might
      // as well support them.
      ParseMachOHeaderImpl<mach_header>(macho_file, overhead_sink,
                                        std::forward<Func>(loadcmd_func));
      break;
    case MH_MAGIC_64:
      ParseMachOHeaderImpl<mach_header_64>(macho_file, overhead_sink,
                                           std::forward<Func>(loadcmd_func));
      break;
    case MH_CIGAM:
    case MH_CIGAM_64:
      // OS X and Darwin currently only run on x86/x86-64 (little-endian
      // platforms), so we expect basically all Mach-O files to be
      // little-endian.  Additionally, pretty much all CPU architectures
      // are little-endian these days.  ARM has the option to be
      // big-endian, but I can't find any OS that is actually compiled to
      // use big-endian mode.  debian-mips is the only big-endian OS I can
      // find (and maybe SPARC).
      //
      // All of this is to say, this case should only happen if you are
      // running Bloaty on debian-mips.  I consider that uncommon enough
      // (and hard enough to test) that we don't support this until there
      // is a demonstrated need.
      THROW("We don't support cross-endian Mach-O files.");
    default:
      THROW("Corrupt Mach-O file");
  }
}

template <class Func>
void ParseFatHeader(string_view fat_file, RangeSink* overhead_sink,
                    Func&& loadcmd_func) {
  string_view header_data = fat_file;
  auto header = ReadStructAndAdvance<fat_header>(&header_data);
  MaybeAddOverhead(overhead_sink, "[Mach-O Headers]",
                   fat_file.substr(0, sizeof(fat_header)));
  assert(ByteSwap(header.magic) == FAT_MAGIC);
  uint32_t nfat_arch = ByteSwap(header.nfat_arch);

  // Validate that nfat_arch count doesn't exceed header size
  if (nfat_arch > header_data.size() / sizeof(fat_arch)) {
    THROW("invalid nfat_arch count in universal binary header");
  }

  for (uint32_t i = 0; i < nfat_arch; i++) {
    auto arch = ReadStructAndAdvance<fat_arch>(&header_data);
    string_view macho_data =
        StrictSubstr(fat_file, ByteSwap(arch.offset), ByteSwap(arch.size));
    ParseMachOHeader(macho_data, overhead_sink,
                     std::forward<Func>(loadcmd_func));
  }
}

template <class Func>
void ForEachLoadCommand(string_view maybe_fat_file, RangeSink* overhead_sink,
                        Func&& loadcmd_func) {
  uint32_t magic = ReadMagic(maybe_fat_file);
  switch (magic) {
    case MH_MAGIC:
    case MH_MAGIC_64:
    case MH_CIGAM:
    case MH_CIGAM_64:
      ParseMachOHeader(maybe_fat_file, overhead_sink,
                       std::forward<Func>(loadcmd_func));
      break;
    case FAT_CIGAM:
      ParseFatHeader(maybe_fat_file, overhead_sink,
                     std::forward<Func>(loadcmd_func));
      break;
  }
}

// section_64::offset is uint32_t and wraps mod 2^32 in >4 GiB segments (e.g.
// large dSYM __DWARF segments produced by dsymutil).  Reconstruct the 64-bit
// file offset from the enclosing segment when it matches the stored offset.
static uint64_t SectionFileOffset(const segment_command&, const section& sec) {
  return sec.offset;
}

static uint64_t SectionFileOffset(const segment_command_64& seg,
                                  const section_64& sec) {
  // Skip sections outside the segment's file-backed range (e.g. zerofill or
  // malformed headers) and guard seg.fileoff + rel against 64-bit overflow.
  if (sec.addr < seg.vmaddr) {
    return sec.offset;
  }
  uint64_t rel = sec.addr - seg.vmaddr;
  if (rel >= seg.filesize || seg.fileoff > UINT64_MAX - rel) {
    return sec.offset;
  }
  // Only fill in the truncated upper 32 bits when the low 32 bits agree with
  // sec.offset, leaving stripped sections (offset == 0) and mismatched headers
  // unchanged (sub-4 GiB matching sections already equal sec.offset).
  uint64_t derived = seg.fileoff + rel;
  return static_cast<uint32_t>(derived) == sec.offset ? derived : sec.offset;
}

template <class Segment, class Section>
void AddSegmentAsFallback(string_view command_data, string_view file_data,
                          RangeSink* sink) {
  auto segment = ReadStructAndAdvance<Segment>(&command_data);

  if (segment.maxprot == VM_PROT_NONE) {
    return;
  }

  string_view segname = ArrayToStr(segment.segname, 16);

  uint32_t nsects = segment.nsects;

  // Validate that nsects count doesn't exceed command data size
  if (nsects > command_data.size() / sizeof(Section)) {
    THROW("invalid section count in segment");
  }

  for (uint32_t j = 0; j < nsects; j++) {
    auto section = ReadStructAndAdvance<Section>(&command_data);

    // filesize equals vmsize unless the section is zerofill
    uint64_t filesize = section.size;
    switch (section.flags & SECTION_TYPE) {
      case S_ZEROFILL:
      case S_GB_ZEROFILL:
      case S_THREAD_LOCAL_ZEROFILL:
        filesize = 0;
        break;
      default:
        break;
    }

    std::string label = "[" + std::string(segname) + "," +
                        std::string(ArrayToStr(section.sectname, 16)) + "]";
    sink->AddRange(
        "macho_fallback", label, section.addr, section.size,
        StrictSubstr(file_data, SectionFileOffset(segment, section), filesize));
  }

  sink->AddRange("macho_fallback", "[" + std::string(segname) + "]",
                 segment.vmaddr, segment.vmsize,
                 StrictSubstr(file_data, segment.fileoff, segment.filesize));
}

template <class Segment, class Section>
void ParseSegment(LoadCommand cmd, RangeSink* sink) {
  auto segment = ReadStructAndAdvance<Segment>(&cmd.command_data);
  string_view segname = ArrayToStr(segment.segname, 16);

  // For unknown reasons, some load commands will have maxprot = NONE
  // indicating they are not accessible, but will also contain a vmaddr
  // and vmsize.  In practice the vmaddr/vmsize of a section sometimes
  // fall within the segment, but sometimes exceed it, leading to an
  // error about exceeding the base map.
  //
  // Since such segments should not be mapped, we simply ignore the
  // vmaddr/vmsize of such segments.
  bool unmapped = segment.maxprot == VM_PROT_NONE;

  if (sink->data_source() == DataSource::kSegments) {
    if (unmapped) {
      sink->AddFileRange(
          "macho_segment", segname,
          StrictSubstr(cmd.file_data, segment.fileoff, segment.filesize));
    } else {
      sink->AddRange(
          "macho_segment", segname, segment.vmaddr, segment.vmsize,
          StrictSubstr(cmd.file_data, segment.fileoff, segment.filesize));
    }
  } else if (sink->data_source() == DataSource::kSections) {
    uint32_t nsects = segment.nsects;

    // Validate that nsects count doesn't exceed command data size
    if (nsects > cmd.command_data.size() / sizeof(Section)) {
      THROW("invalid section count in segment");
    }

    for (uint32_t j = 0; j < nsects; j++) {
      auto section = ReadStructAndAdvance<Section>(&cmd.command_data);

      // filesize equals vmsize unless the section is zerofill
      uint64_t filesize = section.size;
      switch (section.flags & SECTION_TYPE) {
        case S_ZEROFILL:
        case S_GB_ZEROFILL:
        case S_THREAD_LOCAL_ZEROFILL:
          filesize = 0;
          break;
        default:
          break;
      }

      std::string label = std::string(segname) + "," +
                          std::string(ArrayToStr(section.sectname, 16));
      uint64_t fileoff = SectionFileOffset(segment, section);
      if (unmapped) {
        sink->AddFileRange("macho_section", label,
                           StrictSubstr(cmd.file_data, fileoff, filesize));
      } else {
        sink->AddRange("macho_section", label, section.addr, section.size,
                       StrictSubstr(cmd.file_data, fileoff, filesize));
      }
    }
  } else {
    BLOATY_UNREACHABLE();
  }
}

static bool IsObjectFile(string_view data) {
  constexpr size_t kHeaderSize = sizeof(mach_header);
  if (data.size() < kHeaderSize || ReadMagic(data) == FAT_CIGAM) {
    return false;
  }
  string_view header_data = data;
  auto header = ReadStructAndAdvance<mach_header>(&header_data);
  return header.filetype == MH_OBJECT;
}

static void ParseDyldInfo(const LoadCommand& cmd, RangeSink* sink) {
  auto info = ReadStruct<dyld_info_command>(cmd.command_data);

  sink->AddFileRange(
      "macho_dyld", "Rebase Info",
      StrictSubstr(cmd.file_data, info.rebase_off, info.rebase_size));
  sink->AddFileRange(
      "macho_dyld", "Binding Info",
      StrictSubstr(cmd.file_data, info.bind_off, info.bind_size));
  sink->AddFileRange(
      "macho_dyld", "Weak Binding Info",
      StrictSubstr(cmd.file_data, info.weak_bind_off, info.weak_bind_size));
  sink->AddFileRange(
      "macho_dyld", "Lazy Binding Info",
      StrictSubstr(cmd.file_data, info.lazy_bind_off, info.lazy_bind_size));
  sink->AddFileRange(
      "macho_dyld", "Export Info",
      StrictSubstr(cmd.file_data, info.export_off, info.export_size));
}

static void ParseSymbolTable(const LoadCommand& cmd, RangeSink* sink) {
  auto symtab = ReadStruct<symtab_command>(cmd.command_data);

  size_t size = cmd.is64bit ? sizeof(nlist_64) : sizeof(struct nlist);
  sink->AddFileRange("macho_symtab", "Symbol Table",
                     StrictSubstr(cmd.file_data, symtab.symoff,
                                  CheckedMul(symtab.nsyms, size)));
  sink->AddFileRange(
      "macho_symtab", "String Table",
      StrictSubstr(cmd.file_data, symtab.stroff, symtab.strsize));
}

static void ParseDynamicSymbolTable(const LoadCommand& cmd, RangeSink* sink) {
  auto dysymtab = ReadStruct<dysymtab_command>(cmd.command_data);

  sink->AddFileRange(
      "macho_dynsymtab", "Table of Contents",
      StrictSubstr(cmd.file_data, dysymtab.tocoff,
                   CheckedMul(dysymtab.ntoc, sizeof(dylib_table_of_contents))));
  sink->AddFileRange(
      "macho_dynsymtab", "Module Table",
      StrictSubstr(cmd.file_data, dysymtab.modtaboff,
                   CheckedMul(dysymtab.nmodtab, sizeof(dylib_module_64))));
  sink->AddFileRange(
      "macho_dynsymtab", "Referenced Symbol Table",
      StrictSubstr(cmd.file_data, dysymtab.extrefsymoff,
                   CheckedMul(dysymtab.nextrefsyms, sizeof(dylib_reference))));
  sink->AddFileRange(
      "macho_dynsymtab", "Indirect Symbol Table",
      StrictSubstr(cmd.file_data, dysymtab.indirectsymoff,
                   CheckedMul(dysymtab.nindirectsyms, sizeof(uint32_t))));
  sink->AddFileRange(
      "macho_dynsymtab", "External Relocation Entries",
      StrictSubstr(cmd.file_data, dysymtab.extreloff,
                   CheckedMul(dysymtab.nextrel, sizeof(relocation_info))));
  sink->AddFileRange("macho_dynsymtab", "Local Relocation Entries",
                     StrictSubstr(cmd.file_data, dysymtab.locreloff,
                                  CheckedMul(dysymtab.nlocrel,
                                             sizeof(struct relocation_info))));
}

static void ParseLinkeditCommand(string_view label, const LoadCommand& cmd,
                                 RangeSink* sink) {
  auto linkedit = ReadStruct<linkedit_data_command>(cmd.command_data);
  sink->AddFileRange(
      "macho_linkedit", label,
      StrictSubstr(cmd.file_data, linkedit.dataoff, linkedit.datasize));
}

void ParseLoadCommand(const LoadCommand& cmd, RangeSink* sink) {
  switch (cmd.cmd) {
    case LC_SEGMENT_64:
      ParseSegment<segment_command_64, section_64>(cmd, sink);
      break;
    case LC_SEGMENT:
      ParseSegment<segment_command, section>(cmd, sink);
      break;
    case LC_DYLD_INFO:
    case LC_DYLD_INFO_ONLY:
      ParseDyldInfo(cmd, sink);
      break;
    case LC_SYMTAB:
      ParseSymbolTable(cmd, sink);
      break;
    case LC_DYSYMTAB:
      ParseDynamicSymbolTable(cmd, sink);
      break;
    case LC_CODE_SIGNATURE:
      ParseLinkeditCommand("Code Signature", cmd, sink);
      break;
    case LC_SEGMENT_SPLIT_INFO:
      ParseLinkeditCommand("Segment Split Info", cmd, sink);
      break;
    case LC_FUNCTION_STARTS:
      ParseLinkeditCommand("Function Start Addresses", cmd, sink);
      break;
    case LC_DATA_IN_CODE:
      ParseLinkeditCommand("Table of Non-instructions", cmd, sink);
      break;
    case LC_DYLIB_CODE_SIGN_DRS:
      ParseLinkeditCommand("Code Signing DRs", cmd, sink);
      break;
    case LC_LINKER_OPTIMIZATION_HINT:
      ParseLinkeditCommand("Optimization Hints", cmd, sink);
      break;
    case LC_DYLD_CHAINED_FIXUPS:
      ParseLinkeditCommand("Chained Fixups", cmd, sink);
      break;
    case LC_DYLD_EXPORTS_TRIE:
      ParseLinkeditCommand("Exports Trie", cmd, sink);
      break;
  }
}

void ParseLoadCommands(RangeSink* sink) {
  ForEachLoadCommand(
      sink->input_file().data(), sink,
      [sink](const LoadCommand& cmd) { ParseLoadCommand(cmd, sink); });
}

struct LiteralSection {
  uint64_t vmaddr;
  uint64_t end;
  uint64_t entry_size;  // 0 for S_CSTRING_LITERALS; fixed byte size otherwise.
  string_view data;     // Section bytes for S_CSTRING_LITERALS.
};

template <class Segment, class Section>
void CollectLiteralSections(LoadCommand cmd,
                            std::vector<LiteralSection>* sections) {
  auto segment = ReadStructAndAdvance<Segment>(&cmd.command_data);
  if (segment.maxprot == VM_PROT_NONE) {
    return;
  }
  uint32_t nsects = segment.nsects;
  if (nsects > cmd.command_data.size() / sizeof(Section)) {
    THROW("invalid section count in segment");
  }
  for (uint32_t j = 0; j < nsects; j++) {
    auto section = ReadStructAndAdvance<Section>(&cmd.command_data);
    uint64_t entry_size = 0;
    switch (section.flags & SECTION_TYPE) {
      case S_CSTRING_LITERALS:
        break;
      case S_4BYTE_LITERALS:
        entry_size = 4;
        break;
      case S_8BYTE_LITERALS:
        entry_size = 8;
        break;
      case S_16BYTE_LITERALS:
        entry_size = 16;
        break;
      case S_LITERAL_POINTERS:
        entry_size = cmd.is64bit ? 8 : 4;
        break;
      default:
        continue;
    }
    uint64_t sec_addr = section.addr;
    uint64_t sec_size = section.size;
    if (sec_size == 0 || sec_size > UINT64_MAX - sec_addr) {
      continue;
    }
    uint64_t fileoff = SectionFileOffset(segment, section);
    string_view sec_data;
    if (entry_size == 0 && fileoff <= cmd.file_data.size() &&
        sec_size <= cmd.file_data.size() - fileoff) {
      sec_data = StrictSubstr(cmd.file_data, fileoff, sec_size);
    }
    sections->push_back({sec_addr, sec_addr + sec_size, entry_size, sec_data});
  }
}

uint64_t LiteralSymbolSize(const std::vector<LiteralSection>& sections,
                           uint64_t addr) {
  auto it = std::upper_bound(
      sections.begin(), sections.end(), addr,
      [](uint64_t a, const LiteralSection& s) { return a < s.vmaddr; });
  if (it == sections.begin()) {
    return RangeSink::kUnknownSize;
  }
  const LiteralSection& sec = *--it;
  if (addr >= sec.end) {
    return RangeSink::kUnknownSize;
  }
  if (sec.entry_size > 0) {
    return std::min(sec.entry_size, sec.end - addr);
  }
  uint64_t off = addr - sec.vmaddr;
  if (off >= sec.data.size()) {
    return RangeSink::kUnknownSize;
  }
  size_t nul = sec.data.substr(static_cast<size_t>(off)).find('\0');
  return nul == string_view::npos ? RangeSink::kUnknownSize : nul + 1;
}

template <class NList>
void ParseSymbolsFromSymbolTable(
    const LoadCommand& cmd, const std::vector<LiteralSection>& literal_sections,
    RangeSink* sink) {
  auto symtab_cmd = ReadStruct<symtab_command>(cmd.command_data);

  // Validate that nsyms count doesn't cause overflow or exceed file size
  uint32_t nsyms = symtab_cmd.nsyms;
  if (nsyms > cmd.file_data.size() / sizeof(NList)) {
    THROW("invalid symbol count in symbol table");
  }

  string_view symtab =
      StrictSubstr(cmd.file_data, symtab_cmd.symoff, nsyms * sizeof(NList));
  string_view strtab =
      StrictSubstr(cmd.file_data, symtab_cmd.stroff, symtab_cmd.strsize);

  for (uint32_t i = 0; i < nsyms; i++) {
    const char* sym_start = symtab.data();
    auto sym = ReadStructAndAdvance<NList>(&symtab);
    string_view sym_range(sym_start, sizeof(NList));

    if ((sym.n_type & N_STAB) || (sym.n_type & N_TYPE) != N_SECT ||
        sym.n_value == 0) {
      continue;
    }

    string_view name_region = StrictSubstr(strtab, sym.n_un.n_strx);
    string_view name = ReadNullTerminated(&name_region);

    if (sink->data_source() >= DataSource::kSymbols) {
      uint64_t size = LiteralSymbolSize(literal_sections, sym.n_value);
      sink->AddVMRange("macho_symbols", sym.n_value, size,
                       ItaniumDemangle(name, sink->data_source()));
    }

    // Capture the trailing NULL.
    name = string_view(name.data(), name.size() + 1);
    sink->AddFileRangeForVMAddr("macho_symtab_name", sym.n_value, name);
    sink->AddFileRangeForVMAddr("macho_symtab_sym", sym.n_value, sym_range);
  }
}

void ParseSymbols(string_view file_data, RangeSink* sink) {
  std::vector<LiteralSection> lits;
  if (sink->data_source() >= DataSource::kSymbols) {
    ForEachLoadCommand(
        sink->input_file().data(), nullptr, [&lits](const LoadCommand& cmd) {
          if (cmd.cmd == LC_SEGMENT_64) {
            CollectLiteralSections<segment_command_64, section_64>(cmd, &lits);
          } else if (cmd.cmd == LC_SEGMENT) {
            CollectLiteralSections<segment_command, section>(cmd, &lits);
          }
        });
    std::stable_sort(lits.begin(), lits.end(),
                     [](const LiteralSection& a, const LiteralSection& b) {
                       return a.vmaddr < b.vmaddr;
                     });
  }
  ForEachLoadCommand(file_data, sink, [&lits, sink](const LoadCommand& cmd) {
    switch (cmd.cmd) {
      case LC_SYMTAB:
        if (cmd.is64bit) {
          ParseSymbolsFromSymbolTable<nlist_64>(cmd, lits, sink);
        } else {
          ParseSymbolsFromSymbolTable<struct nlist>(cmd, lits, sink);
        }
        break;
      case LC_DYSYMTAB:
        // ParseSymbolsFromDynamicSymbolTable(command_data, file_data, sink);
        break;
    }
  });
}

static void AddMachOFallback(RangeSink* sink) {
  ForEachLoadCommand(sink->input_file().data(), sink,
                     [sink](const LoadCommand& cmd) {
                       switch (cmd.cmd) {
                         case LC_SEGMENT_64:
                           AddSegmentAsFallback<segment_command_64, section_64>(
                               cmd.command_data, cmd.file_data, sink);
                           break;
                         case LC_SEGMENT:
                           AddSegmentAsFallback<segment_command, section>(
                               cmd.command_data, cmd.file_data, sink);
                           break;
                       }
                     });
  sink->AddFileRange("macho_fallback", "[Unmapped]", sink->input_file().data());
}

template <class Segment, class Section>
void ReadDebugSectionsFromSegment(LoadCommand cmd, dwarf::File* dwarf) {
  auto segment = ReadStructAndAdvance<Segment>(&cmd.command_data);
  string_view segname = ArrayToStr(segment.segname, 16);

  if (segname != "__DWARF") {
    return;
  }

  uint32_t nsects = segment.nsects;

  // Validate that nsects count doesn't exceed command data size
  if (nsects > cmd.command_data.size() / sizeof(Section)) {
    THROW("invalid section count in segment");
  }

  for (uint32_t j = 0; j < nsects; j++) {
    auto section = ReadStructAndAdvance<Section>(&cmd.command_data);
    string_view sectname = ArrayToStr(section.sectname, 16);

    // filesize equals vmsize unless the section is zerofill
    uint64_t filesize = section.size;
    switch (section.flags & SECTION_TYPE) {
      case S_ZEROFILL:
      case S_GB_ZEROFILL:
      case S_THREAD_LOCAL_ZEROFILL:
        filesize = 0;
        break;
      default:
        break;
    }

    string_view contents = StrictSubstr(
        cmd.file_data, SectionFileOffset(segment, section), filesize);

    if (sectname.find("__debug_") == 0) {
      sectname.remove_prefix(string_view("__debug_").size());
      dwarf->SetFieldByName(sectname, contents);
    } else if (sectname.find("__zdebug_") == 0) {
      sectname.remove_prefix(string_view("__zdebug_").size());
      string_view* member = dwarf->GetFieldByName(sectname);
      if (!member || ReadBytes(4, &contents) != "ZLIB") {
        continue;
      }
      auto uncompressed_size = ReadBigEndian<uint64_t>(&contents);
      *member =
          ZlibDecompress(contents, uncompressed_size, &dwarf->owned_buffers);
    }
  }
}

static void ReadDebugSectionsFromMachO(const InputFile& file,
                                       dwarf::File* dwarf) {
  dwarf->file = &file;
  dwarf->open = &ReadDebugSectionsFromMachO;
  dwarf->endian = GetMachineEndian();
  ForEachLoadCommand(file.data(), nullptr, [dwarf](const LoadCommand& cmd) {
    switch (cmd.cmd) {
      case LC_SEGMENT_64:
        ReadDebugSectionsFromSegment<segment_command_64, section_64>(cmd,
                                                                     dwarf);
        break;
      case LC_SEGMENT:
        ReadDebugSectionsFromSegment<segment_command, section>(cmd, dwarf);
        break;
    }
  });
}

class MachOObjectFile : public ObjectFile {
 public:
  MachOObjectFile(std::unique_ptr<InputFile> file_data)
      : ObjectFile(std::move(file_data)) {}

  FileFormat format() const override { return FileFormat::kMachO; }

  std::string GetBuildId() const override {
    std::string id;

    ForEachLoadCommand(file_data().data(), nullptr, [&id](LoadCommand cmd) {
      if (cmd.cmd == LC_UUID) {
        auto uuid_cmd = ReadStructAndAdvance<uuid_command>(&cmd.command_data);
        if (!cmd.command_data.empty()) {
          THROWF("Unexpected excess uuid data: $0", cmd.command_data.size());
        }
        id.resize(sizeof(uuid_cmd.uuid));
        memcpy(&id[0], &uuid_cmd.uuid[0], sizeof(uuid_cmd.uuid));
      }
    });

    return id;
  }

  void ProcessFile(const std::vector<RangeSink*>& sinks) const override {
    for (auto sink : sinks) {
      CheckSupported(sink->data_source());
      switch (sink->data_source()) {
        case DataSource::kSegments:
        case DataSource::kSections:
          ParseLoadCommands(sink);
          break;
        case DataSource::kSymbols:
        case DataSource::kRawSymbols:
        case DataSource::kShortSymbols:
        case DataSource::kFullSymbols:
          ParseSymbols(debug_file().file_data().data(), sink);
          break;
        case DataSource::kCompileUnits: {
          DualMap symbol_map;
          NameMunger empty_munger;
          RangeSink symbol_sink(&sink->input_file(), sink->options(),
                                DataSource::kRawSymbols,
                                &sinks[0]->MapAtIndex(0));
          symbol_sink.AddOutput(&symbol_map, &empty_munger);
          ParseSymbols(debug_file().file_data().data(), &symbol_sink);
          AddMachOFallback(&symbol_sink);
          dwarf::File dwarf;
          ReadDebugSectionsFromMachO(debug_file().file_data(), &dwarf);
          ReadDWARFCompileUnits(dwarf, symbol_map, sink);
          ParseSymbols(sink->input_file().data(), sink);
          break;
        }
        case DataSource::kInlines: {
          dwarf::File dwarf;
          ReadDebugSectionsFromMachO(debug_file().file_data(), &dwarf);
          ReadDWARFInlines(dwarf, sink, true);
          break;
        }
        case DataSource::kArchs: {
          ProcessArchitectures(sink);
          break;
        }
        case DataSource::kArchiveMembers:
        default:
          THROW("Mach-O doesn't support this data source");
      }
      AddMachOFallback(sink);
    }
  }

  void ProcessArchitectures(RangeSink* sink) const {
    uint32_t magic = ReadMagic(file_data().data());

    if (magic == FAT_CIGAM) {
      string_view header_data = file_data().data();
      auto header = ReadStructAndAdvance<fat_header>(&header_data);
      uint32_t nfat_arch = ByteSwap(header.nfat_arch);

      for (uint32_t i = 0; i < nfat_arch; i++) {
        auto arch = ReadStructAndAdvance<fat_arch>(&header_data);
        uint32_t cputype = ByteSwap(arch.cputype);
        uint32_t cpusubtype = ByteSwap(arch.cpusubtype);
        uint32_t offset = ByteSwap(arch.offset);
        uint32_t size = ByteSwap(arch.size);

        std::string arch_name = CpuTypeToString(cputype, cpusubtype);
        string_view slice_data = StrictSubstr(file_data().data(), offset, size);

        sink->AddFileRange("archs", arch_name, slice_data);
      }
    } else {
      auto header = ReadStruct<mach_header>(file_data().data());
      std::string arch_name =
          CpuTypeToString(header.cputype, header.cpusubtype);

      sink->AddFileRange("archs", arch_name, file_data().data());
    }
  }

  bool GetDisassemblyInfo(std::string_view /*symbol*/,
                          DataSource /*symbol_source*/,
                          DisassemblyInfo* /*info*/) const override {
    WARN("Mach-O files do not support disassembly yet");
    return false;
  }

  bool SupportsDataSource(DataSource source) const override {
    switch (source) {
      case DataSource::kSegments:
      case DataSource::kSections:
      case DataSource::kSymbols:
      case DataSource::kRawSymbols:
      case DataSource::kShortSymbols:
      case DataSource::kFullSymbols:
      case DataSource::kArchs:
        return true;
      case DataSource::kCompileUnits:
      case DataSource::kInlines:
        return !IsObjectFile(file_data().data());
      default:
        return false;
    }
  }
};

}  // namespace macho

std::unique_ptr<ObjectFile> TryOpenMachOFile(std::unique_ptr<InputFile>& file) {
  constexpr size_t kMagicSize = sizeof(uint32_t);
  if (file->data().size() < kMagicSize) {
    return nullptr;
  }
  uint32_t magic = macho::ReadMagic(file->data());

  // We only support little-endian host and little endian binaries (see
  // ParseMachOHeader() for more rationale).  Fat headers are always on disk as
  // big-endian.
  if (magic == MH_MAGIC || magic == MH_MAGIC_64 || magic == FAT_CIGAM) {
    return std::unique_ptr<ObjectFile>(
        new macho::MachOObjectFile(std::move(file)));
  }

  return nullptr;
}

}  // namespace bloaty
