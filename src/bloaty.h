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

// This file contains APIs for use within Bloaty.  None of these APIs have any
// guarantees whatsoever about their stability!  The public API for bloaty is
// its command-line interface.

#ifndef BLOATY_H_
#define BLOATY_H_

#include <stdlib.h>
#define __STDC_LIMIT_MACROS
#define __STDC_FORMAT_MACROS
#include <inttypes.h>
#include <stdint.h>

#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "options.h"
#include "range_map.h"
#include "re.h"
#include "util.h"

namespace bloaty {

namespace dwarf {
class CU;
struct File;
}  // namespace dwarf

extern int verbose_level;

class NameMunger;
struct DualMap;
struct DisassemblyInfo;

class InputFile {
 public:
  InputFile(std::string_view filename) : filename_(filename) {}
  InputFile(const InputFile&) = delete;
  InputFile& operator=(const InputFile&) = delete;
  virtual ~InputFile() {}

  const std::string& filename() const { return filename_; }
  std::string_view data() const { return data_; }

 private:
  const std::string filename_;

 protected:
  std::string_view data_;
};

class MemoryInputFile final : public InputFile {
 public:
  explicit MemoryInputFile(std::string_view data,
                           std::string_view filename = "mem")
      : InputFile(filename) {
    data_ = data;
  }
};

class InputFileFactory {
 public:
  virtual ~InputFileFactory() {}

  // Returns nullptr if the file could not be opened without printing or
  // throwing.  If |error| is non-null, writes a diagnostic to |*error|.
  virtual std::unique_ptr<InputFile> TryOpenFile(
      std::string_view filename, std::string* error = nullptr) const = 0;

  // Throws if the file could not be opened.
  std::unique_ptr<InputFile> OpenFile(const std::string& filename) const;
};

class MmapInputFileFactory : public InputFileFactory {
 public:
  std::unique_ptr<InputFile> TryOpenFile(
      std::string_view filename, std::string* error = nullptr) const override;
};

// NOTE: all sizes are uint64, even on 32-bit platforms:
//   - 32-bit platforms can have files >4GB in some cases.
//   - for object files (not executables/shared libs) we pack both a section
//     index and an address into the "vmaddr" value, and we need enough bits to
//     safely do this.

// A RangeSink allows data sources to assign labels to ranges of VM address
// space and/or file offsets.
class RangeSink {
 public:
  RangeSink(const InputFile* file, const TraceOptions& options,
            DataSource data_source, const DualMap* translator,
            const InputFileFactory* file_factory = nullptr);
  RangeSink(const RangeSink&) = delete;
  RangeSink& operator=(const RangeSink&) = delete;
  ~RangeSink();

  const TraceOptions& options() const { return options_; }

  void AddOutput(DualMap* map, const NameMunger* munger);

  DataSource data_source() const { return data_source_; }
  const InputFile& input_file() const { return *file_; }
  bool IsBaseMap() const { return translator_ == nullptr; }
  const InputFileFactory* file_factory() const { return file_factory_; }

  // If vmsize or filesize is zero, this mapping is presumed not to exist in
  // that domain.  For example, .bss mappings don't exist in the file, and
  // .debug_* mappings don't exist in memory.
  void AddRange(const char* analyzer, std::string_view name, uint64_t vmaddr,
                uint64_t vmsize, uint64_t fileoff, uint64_t filesize);

  void AddRange(const char* analyzer, std::string_view name, uint64_t vmaddr,
                uint64_t vmsize, std::string_view file_range) {
    // |file_range| does not necessarily point into this file.  Sections with
    // no file contents (SHT_NOBITS, p_filesz == 0) carry an empty view whose
    // data pointer is null, and decompressed debug sections live in a separate
    // buffer.  Subtracting the file's base pointer from such a view has no
    // defined result, so resolve the offset with FileOffset() and record no
    // file range when it does not resolve.
    uint64_t fileoff = 0;
    uint64_t filesize = 0;
    if (!file_range.empty()) {
      if (std::optional<uint64_t> offset = FileOffset(file_range.data())) {
        fileoff = *offset;
        filesize = file_range.size();
      }
    }
    AddRange(analyzer, name, vmaddr, vmsize, fileoff, filesize);
  }

  void AddFileRange(const char* analyzer, std::string_view name,
                    uint64_t fileoff, uint64_t filesize);

  // Like AddFileRange(), but the label is whatever label was previously
  // assigned to VM address |label_from_vmaddr|.  If no existing label is
  // assigned to |label_from_vmaddr|, this function does nothing.
  void AddFileRangeForVMAddr(const char* analyzer, uint64_t label_from_vmaddr,
                             std::string_view file_range);
  void AddVMRangeForVMAddr(const char* analyzer, uint64_t label_from_vmaddr,
                           uint64_t addr, uint64_t size);

  // Applies this label from |from_file_range| to |file_range|, but only if the
  // entire |from_file_range| has a single label.  If not, this does nothing.
  void AddFileRangeForFileRange(const char* analyzer,
                                std::string_view from_file_range,
                                std::string_view file_range);

  void AddFileRange(const char* analyzer, std::string_view name,
                    std::string_view file_range) {
    // When separate debug files are being used, the DWARF analyzer will try to
    // add sections of the debug file.  We want to prevent this because we only
    // want to profile the main file (not the debug file), so we filter these
    // out.  This approach is simple to implement, but does result in some
    // useless work being done.  We may want to avoid doing this useless work in
    // the first place.
    if (std::optional<uint64_t> offset = FileOffset(file_range.data())) {
      AddFileRange(analyzer, name, *offset, file_range.size());
    }
  }

  // The VM-only functions below may not be used to populate the base map!

  // Adds a region to the memory map.  It should not overlap any previous
  // region added with Add(), but it should overlap the base memory map.
  void AddVMRange(const char* analyzer, uint64_t vmaddr, uint64_t vmsize,
                  std::string_view name);

  // Like Add(), but allows that this addr/size might have previously been added
  // already under a different name.  If so, this name becomes an alias of the
  // previous name.
  //
  // This is for things like symbol tables that sometimes map multiple names to
  // the same physical function.
  void AddVMRangeAllowAlias(const char* analyzer, uint64_t vmaddr,
                            uint64_t size, std::string_view name);

  // Like Add(), but allows that this addr/size might have previously been added
  // already under a different name.  If so, this add is simply ignored.
  //
  // This is for cases like sourcefiles.  Sometimes a single function appears to
  // come from multiple source files.  But if it does, we don't want to alias
  // the entire source file to another, because it's probably only part of the
  // source file that overlaps.
  void AddVMRangeIgnoreDuplicate(const char* analyzer, uint64_t vmaddr,
                                 uint64_t size, std::string_view name);

  const DualMap& MapAtIndex(size_t index) const {
    return *outputs_[index].first;
  }

  // Translates the given pointer (which must be within the range of
  // input_file().data()) to a VM address.
  uint64_t TranslateFileToVM(const char* ptr);
  std::string_view TranslateVMToFile(uint64_t address);
  const DualMap* Translator() { return translator_; }

  static constexpr uint64_t kUnknownSize = RangeMap::kUnknownSize;

 private:
  std::optional<uint64_t> FileOffset(const char* ptr) const {
    std::string_view file_data = file_->data();
    if (file_data.empty()) {
      return std::nullopt;
    }
    std::less<const char*> lt;
    const char* begin = file_data.data();
    if (lt(ptr, begin) || !lt(ptr, begin + file_data.size())) {
      return std::nullopt;
    }
    return static_cast<uint64_t>(ptr - begin);
  }

  bool ContainsVerboseVMAddr(uint64_t vmaddr, uint64_t vmsize);
  bool ContainsVerboseFileOffset(uint64_t fileoff, uint64_t filesize);
  bool IsVerboseForVMRange(uint64_t vmaddr, uint64_t vmsize);
  bool IsVerboseForFileRange(uint64_t fileoff, uint64_t filesize);

  const InputFile* file_;
  const TraceOptions options_;
  DataSource data_source_;
  const DualMap* translator_;
  const InputFileFactory* file_factory_;
  std::vector<std::pair<DualMap*, const NameMunger*>> outputs_;
};

// Decompresses zlib/zstd-formatted data, appending the backing buffer to
// |owned_buffers|. Since the decompressed data is not part of the file, any
// RangeSink::Add*Range() calls to this region will be no-ops.
std::string_view ZlibDecompress(
    std::string_view contents, uint64_t uncompressed_size,
    std::vector<std::unique_ptr<char[]>>* owned_buffers);
std::string_view ZstdDecompress(
    std::string_view contents, uint64_t uncompressed_size,
    std::vector<std::unique_ptr<char[]>>* owned_buffers);

// NameMunger //////////////////////////////////////////////////////////////////

// Use to transform input names according to the user's configuration.
// For example, the user can use regexes.
class NameMunger {
 public:
  NameMunger() {}
  NameMunger(const NameMunger&) = delete;
  NameMunger& operator=(const NameMunger&) = delete;

  // Adds a regex that will be applied to all names.  All regexes will be
  // applied in sequence.
  void AddRegex(const std::string& regex, const std::string& replacement);
  // Returns the first matching rewrite in |*storage|, or |name|.
  std::string_view Munge(std::string_view name, std::string* storage) const;

  bool IsEmpty() const { return regexes_.empty(); }

 private:
  std::vector<std::pair<std::unique_ptr<ReImpl>, std::string>> regexes_;
};

/// SymbolTable holds the symbol table for an object file.
/// It maps symbol names to their address and size.
///
/// This structure is used in src/elf.cc to accumulate symbols from the ELF
/// symbol table, which are then used to look up symbols during disassembly.
class SymbolTable {
 public:
  /// Inserts a symbol into the table.
  /// The name must be guaranteed to outlive the SymbolTable (e.g. it points
  /// into the memory-mapped file).
  /// @return The string_view of the inserted name.
  std::string_view insert(std::string_view name,
                          std::pair<uint64_t, uint64_t> val) {
    table.insert(std::make_pair(name, val));
    return name;
  }

  /// Inserts a symbol into the table.
  /// The name is moved into the SymbolTable and owned by it.
  /// @return The string_view of the inserted name (which points to the owned
  /// string).
  std::string_view insert(std::string&& name,
                          std::pair<uint64_t, uint64_t> val) {
    owned_strings.push_back(std::move(name));
    std::string_view sv = owned_strings.back();
    table.insert(std::make_pair(sv, val));
    return sv;
  }

  /// Inserts a symbol into the table.
  /// The name must be guaranteed to outlive the SymbolTable.
  void insert(std::pair<std::string_view, std::pair<uint64_t, uint64_t>> val) {
    table.insert(val);
  }

  auto find(std::string_view name) const { return table.find(name); }
  auto begin() const { return table.begin(); }
  auto end() const { return table.end(); }
  auto find(std::string_view name) { return table.find(name); }
  auto begin() { return table.begin(); }
  auto end() { return table.end(); }

 private:
  /// Map of symbol name to (address, size) pair.
  std::map<std::string_view, std::pair<uint64_t, uint64_t>> table;

  /// Strings that are owned by this SymbolTable.
  /// This is used for synthetic symbols that don't exist in the file (e.g.
  /// generated during PLT analysis) and thus need storage.
  std::list<std::string> owned_strings;
};

enum class FileFormat { kElf, kMachO, kWebAssembly, kPE, kSourceMap };

// Represents an object/executable file in a format like ELF, Mach-O, PE, etc.
// To support a new file type, implement this interface.
class ObjectFile {
 public:
  ObjectFile(std::unique_ptr<InputFile> file_data)
      : file_data_(std::move(file_data)), debug_file_(this) {}
  virtual ~ObjectFile() {}

  virtual FileFormat format() const = 0;

  virtual std::string GetBuildId() const = 0;

  // Returns true if ProcessFile() supports |source| for this file's format and
  // kind (including any attached debug file or source map).
  virtual bool SupportsDataSource(DataSource source) const = 0;

  // Throws bloaty::Error if SupportsDataSource(source) is false.
  void CheckSupported(DataSource source) const;

  // Process this file, pushing data to |sinks| as appropriate for each data
  // source.  If any debug files match the build id for this file, it will be
  // given here, otherwise it is |this|.
  virtual void ProcessFile(const std::vector<RangeSink*>& sinks) const = 0;

  virtual bool GetDisassemblyInfo(std::string_view symbol,
                                  DataSource symbol_source,
                                  DisassemblyInfo* info) const = 0;

  const InputFile& file_data() const { return *file_data_; }

  // Sets the debug file for |this|.  |file| must outlive this instance.
  void set_debug_file(const ObjectFile* file) {
    assert(file != nullptr);
    debug_file_ = file;
  }

  const ObjectFile& debug_file() const { return *debug_file_; }

 private:
  std::unique_ptr<InputFile> file_data_;
  const ObjectFile* debug_file_;
};

std::unique_ptr<ObjectFile> TryOpenObjectFile(std::unique_ptr<InputFile>& file);
std::unique_ptr<ObjectFile> TryOpenELFFile(std::unique_ptr<InputFile>& file);
std::unique_ptr<ObjectFile> TryOpenMachOFile(std::unique_ptr<InputFile>& file);
std::unique_ptr<ObjectFile> TryOpenWebAssemblyFile(
    std::unique_ptr<InputFile>& file);
std::unique_ptr<ObjectFile> TryOpenPEFile(std::unique_ptr<InputFile>& file);
std::unique_ptr<ObjectFile> TryOpenSourceMapFile(
    std::unique_ptr<InputFile>& file, std::string build_id);

// Provided by dwarf.cc.  To use these, a module should fill in a dwarf::File
// and then call these functions.
void ReadDWARFCompileUnits(const dwarf::File& file, const DualMap& map,
                           const dwarf::CU* skeleton, RangeSink* sink);
inline void ReadDWARFCompileUnits(const dwarf::File& file, const DualMap& map,
                                  RangeSink* sink) {
  return ReadDWARFCompileUnits(file, map, nullptr, sink);
}
void ReadDWARFInlines(const dwarf::File& file, RangeSink* sink,
                      bool include_line);
void ReadEhFrame(std::string_view contents, RangeSink* sink, bool is_64bit,
                 Endian endian);
void ReadEhFrameHdr(std::string_view contents, RangeSink* sink, bool is_64bit,
                    Endian endian);

// Demangle C++ symbols according to the Itanium ABI.  The |source| argument
// controls what demangling mode we are using.
std::string ItaniumDemangle(std::string_view symbol, DataSource source);

// DualMap /////////////////////////////////////////////////////////////////////

// Contains a RangeMap for VM space and file space for a given file.

struct DualMap {
  RangeMap vm_map;
  RangeMap file_map;
};

// Top-level API ///////////////////////////////////////////////////////////////

// This should only be used by main.cc, unit tests, and the fuzz target.

class Rollup;

struct DomainSizes {
  int64_t vm;
  int64_t file;
};

struct RollupRow {
  RollupRow(const std::string& name_) : name(name_) {}

  std::string name;
  DomainSizes size = {0, 0};
  DomainSizes filtered_size = {0, 0};

  int64_t other_count = 0;
  int64_t sortkey;
  double vmpercent;
  double filepercent;

  // The size of the base in a diff mode. Otherwise stay 0.
  DomainSizes old_size = {0, 0};

  std::vector<RollupRow> sorted_children;

  static bool Compare(const RollupRow& a, const RollupRow& b) {
    // Sort value high-to-low.
    if (a.sortkey != b.sortkey) {
      return a.sortkey > b.sortkey;
    }
    // Sort name low to high.
    return a.name < b.name;
  }
};

struct RollupOutput {
 public:
  RollupOutput() : toplevel_row_("TOTAL") {}
  RollupOutput(const RollupOutput&) = delete;
  RollupOutput& operator=(const RollupOutput&) = delete;

  void AddDataSourceName(std::string_view name) {
    source_names_.emplace_back(std::string(name));
  }

  const std::vector<std::string>& source_names() const { return source_names_; }
  void Print(const OutputOptions& options, std::ostream* out);
  void SetDisassembly(std::string_view disassembly) {
    disassembly_ = std::string(disassembly);
  }

  std::string_view GetDisassembly() { return disassembly_; }

  // For debugging.
  const RollupRow& toplevel_row() const { return toplevel_row_; }
  bool diff_mode() const { return diff_mode_; }

 private:
  friend class Rollup;

  std::vector<std::string> source_names_;
  RollupRow toplevel_row_;
  std::string disassembly_;

  // When we are in diff mode, rollup sizes are relative to the baseline.
  bool diff_mode_ = false;

  static bool IsSame(const std::string& a, const std::string& b);
  void PrettyPrint(const OutputOptions& options, std::ostream* out) const;
  void PrintToCSV(std::ostream* out, bool tabs, bool csvDiff) const;
  void PrettyPrintRow(const RollupRow& row, size_t indent,
                      const OutputOptions& options, std::ostream* out) const;
  void PrettyPrintTree(const RollupRow& row, size_t indent,
                       const OutputOptions& options, std::ostream* out) const;
  void PrintRowToCSV(const RollupRow& row,
                     std::vector<std::string> parent_labels, std::ostream* out,
                     bool tabs, bool csvDiff) const;
  void PrintTreeToCSV(const RollupRow& row,
                      std::vector<std::string> parent_labels, std::ostream* out,
                      bool tabs, bool csvDiff) const;
};

bool BloatyMain(const AnalysisOptions& options,
                const InputFileFactory& file_factory,
                const OutputOptions& output_options, RollupOutput* output,
                std::string* error);

// Scans |file| for resolved |sources| (not kSymbols) with default options and
// no auxiliary disk I/O, populating an empty |output|.
void ScanObjectFile(const ObjectFile& file, std::span<const DataSource> sources,
                    RollupOutput* output);

}  // namespace bloaty

#endif
