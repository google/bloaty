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

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cli.h"
#include "config_proto.h"
#include "disassemble.h"
#include "dwarf/debug_info.h"
#include "dwarf/line_info.h"
#include "dwarf_constants.h"
#include "test.h"
#include "util.h"

TEST_F(BloatyTest, NoSections) { RunBloaty({"bloaty", "01-no-sections.bin"}); }

TEST_F(BloatyTest, SectionCountOverflow) {
  RunBloaty({"bloaty", "02-section-count-overflow.o"});
}

TEST_F(BloatyTest, InlinesOnSmallFile) {
  RunBloaty({"bloaty", "-d", "compileunits",
             "03-small-binary-that-crashed-inlines.bin"});
  RunBloaty(
      {"bloaty", "-d", "inlines", "03-small-binary-that-crashed-inlines.bin"});
  EXPECT_EQ(top_row_->size.vm, 2340);
}

TEST_F(BloatyTest, GoBinary) {
  RunBloaty({"bloaty", "-d", "compileunits", "04-go-binary-with-ref-addr.bin"});
  RunBloaty({"bloaty", "-d", "inlines", "04-go-binary-with-ref-addr.bin"});
}

TEST_F(BloatyTest, ImplicitConstAndLineStrp) {
  RunBloaty(
      {"bloaty", "-d", "compileunits", "05-implicit-const-and-line-strp.bin"});
  RunBloaty({"bloaty", "-d", "inlines", "05-implicit-const-and-line-strp.bin"});
}

TEST_F(BloatyTest, MultiThreaded) {
  RunBloaty({"bloaty", "02-section-count-overflow.o"});
  size_t file_size = top_row_->size.file;

  // Bloaty doesn't know or care that you are passing the same file multiple
  // times.
  std::vector<std::string> args{"bloaty"};
  const int count = 100;
  for (int i = 0; i < count; i++) {
    args.push_back("02-section-count-overflow.o");
  }
  RunBloaty(args);  // Heavily multithreaded test.
  EXPECT_EQ(top_row_->size.file, file_size * 100);
}

TEST(UtilTest, ReadUntilEmpty) {
  std::string_view null_empty;
  ASSERT_EQ(null_empty.data(), nullptr);
  EXPECT_TRUE(bloaty::ReadUntil(&null_empty, '\0').empty());
  EXPECT_THROW(bloaty::ReadUntilConsuming(&null_empty, '"'), bloaty::Error);
  EXPECT_THROW(bloaty::ReadNullTerminated(&null_empty), bloaty::Error);
}

TEST(UtilTest, ByteSwapSignedAndUnsigned) {
  EXPECT_EQ(bloaty::ByteSwap<uint16_t>(0x1234u), 0x3412u);
  EXPECT_EQ(bloaty::ByteSwap<uint32_t>(0x12345678u), 0x78563412u);
  EXPECT_EQ(bloaty::ByteSwap<uint64_t>(0x0102030405060708ULL),
            0x0807060504030201ULL);
  EXPECT_EQ(bloaty::ByteSwap<int16_t>(-16), static_cast<int16_t>(0xf0ffu));
  EXPECT_EQ(bloaty::ByteSwap<int32_t>(-16), static_cast<int32_t>(0xf0ffffffu));
  EXPECT_EQ(bloaty::ByteSwap<int64_t>(-16),
            static_cast<int64_t>(0xf0ffffffffffffffULL));
  EXPECT_EQ(bloaty::ByteSwap<int32_t>(static_cast<int32_t>(0x80000001u)),
            static_cast<int32_t>(0x01000080u));
}

TEST(UtilTest, ReadEndianAndUint24) {
  auto read_bytes = [](const unsigned char* bytes, size_t len) {
    return std::string_view(reinterpret_cast<const char*>(bytes), len);
  };

  {
    const unsigned char kBytes[] = {0x12, 0x34, 0x56, 0x78,
                                    0x9a, 0xbc, 0xde, 0xf0};
    auto le = read_bytes(kBytes, sizeof(kBytes));
    EXPECT_EQ(bloaty::ReadEndian<uint16_t>(&le, bloaty::Endian::kLittle),
              0x3412u);
    EXPECT_EQ(bloaty::ReadEndian<uint32_t>(&le, bloaty::Endian::kLittle),
              0xbc9a7856u);
    EXPECT_EQ(le.size(), 2u);

    auto be = read_bytes(kBytes, sizeof(kBytes));
    EXPECT_EQ(bloaty::ReadEndian<uint16_t>(&be, bloaty::Endian::kBig), 0x1234u);
    EXPECT_EQ(bloaty::ReadEndian<uint32_t>(&be, bloaty::Endian::kBig),
              0x56789abcu);
    EXPECT_EQ(be.size(), 2u);

    auto be64 = read_bytes(kBytes, sizeof(kBytes));
    EXPECT_EQ(bloaty::ReadEndian<uint64_t>(&be64, bloaty::Endian::kBig),
              0x123456789abcdef0ULL);
    auto le64 = read_bytes(kBytes, sizeof(kBytes));
    EXPECT_EQ(bloaty::ReadEndian<uint64_t>(&le64, bloaty::Endian::kLittle),
              0xf0debc9a78563412ULL);
  }

  {
    const unsigned char kSignedBE[] = {0xff, 0xf0, 0x80, 0x00, 0x00,
                                       0x00, 0xff, 0xff, 0xff, 0xff,
                                       0xff, 0xff, 0xff, 0xf0};
    auto s = read_bytes(kSignedBE, sizeof(kSignedBE));
    EXPECT_EQ(bloaty::ReadEndian<int16_t>(&s, bloaty::Endian::kBig), -16);
    EXPECT_EQ(bloaty::ReadEndian<int32_t>(&s, bloaty::Endian::kBig), INT32_MIN);
    EXPECT_EQ(bloaty::ReadEndian<int64_t>(&s, bloaty::Endian::kBig), -16);
    EXPECT_TRUE(s.empty());
  }

  {
    const unsigned char kThree[] = {0x01, 0x02, 0x03, 0xaa};
    auto be3 = read_bytes(kThree, sizeof(kThree));
    EXPECT_EQ(bloaty::ReadUint24(&be3, bloaty::Endian::kBig), 0x010203u);
    EXPECT_EQ(be3.size(), 1u);
    EXPECT_EQ(bloaty::ReadEndian<uint8_t>(&be3, bloaty::Endian::kBig), 0xaau);

    auto le3 = read_bytes(kThree, sizeof(kThree));
    EXPECT_EQ(bloaty::ReadUint24(&le3, bloaty::Endian::kLittle), 0x030201u);
    EXPECT_EQ(le3.size(), 1u);
    EXPECT_EQ(bloaty::ReadEndian<uint8_t>(&le3, bloaty::Endian::kLittle),
              0xaau);
  }

  {
    const unsigned char kShort[] = {0x01, 0x02};
    auto s1 = read_bytes(kShort, sizeof(kShort));
    EXPECT_THROW(bloaty::ReadUint24(&s1, bloaty::Endian::kBig), bloaty::Error);
    auto s2 = read_bytes(kShort, sizeof(kShort));
    EXPECT_THROW(bloaty::ReadEndian<uint32_t>(&s2, bloaty::Endian::kBig),
                 bloaty::Error);
  }
}

TEST(UtilTest, CheckedAlignUp) {
  EXPECT_EQ(bloaty::CheckedAlignUp(0, 4), 0ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(1, 4), 4ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(12, 8), 16ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(20, 8), 24ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(UINT32_MAX, 4), 0x100000000ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(UINT32_MAX, 8), 0x100000000ULL);
  EXPECT_EQ(bloaty::CheckedAlignUp(UINT64_MAX - 7, 8), UINT64_MAX - 7);
  EXPECT_THROW(bloaty::CheckedAlignUp(UINT64_MAX - 6, 8), bloaty::Error);
  EXPECT_THROW(bloaty::CheckedAlignUp(UINT64_MAX, 4), bloaty::Error);
}

TEST(NameMungerTest, EmptyFastPathAndRegexRewrite) {
  bloaty::NameMunger empty;
  EXPECT_TRUE(empty.IsEmpty());
  std::string storage = "sentinel";
  std::string_view empty_input = "unchanged_symbol";
  std::string_view empty_result = empty.Munge(empty_input, &storage);
  EXPECT_EQ(empty_result, empty_input);
  EXPECT_EQ(empty_result.data(), empty_input.data());
  EXPECT_EQ(storage, "sentinel");

  bloaty::NameMunger munger;
  munger.AddRegex("^foo_(.*)", "bar_\\1");
  EXPECT_FALSE(munger.IsEmpty());

  std::string_view first_match = munger.Munge("foo_test", &storage);
  EXPECT_EQ(first_match, "bar_test");
  EXPECT_EQ(first_match.data(), storage.data());
  EXPECT_EQ(storage, "bar_test");

  std::string_view non_match_input = "other";
  std::string_view non_match = munger.Munge(non_match_input, &storage);
  EXPECT_EQ(non_match, non_match_input);
  EXPECT_EQ(non_match.data(), non_match_input.data());
  EXPECT_EQ(storage, "bar_test");

  std::string_view second_match = munger.Munge("foo_second", &storage);
  EXPECT_EQ(second_match, "bar_second");
  EXPECT_EQ(second_match.data(), storage.data());
  EXPECT_EQ(storage, "bar_second");
}

TEST(DemangleTest, MalformedSwiftSymbolsDoNotCrashOrOverflow) {
  using std::string_view_literals::operator""sv;
  const std::string_view kMalformedSymbols[] = {
      // Stray DependentGenericParam* node (#465).
      "_T0Rv_"sv,
      // Integer overflow in demangleNatural (#477).
      "_T01r1ATY5_A44444444444444444"sv,
      // AutoDiffSubsetParametersThunk with fewer than 5 children (#478).
      "$STJSdSSSSSSSSSSSSSpSrSSP"sv,
      // Null node dereference in demangleMacroExpansion (#494).
      "_$s\xff\xff"
      "2  9         LLfMf         "sv,
      // Signed int overflow in demangleIndex (#495).
      "_T0QR2147483647_A"sv,
      // AutoDiffSubsetParametersThunk optionalGenSig index underflow.
      "$slTJSdSpSrSP"sv,
      // Empty CharVector::append memcpy(nullptr, ..., 0).
      "_$s2,A001__2_A\x01"sv,
      // Signed int overflow in demangleIndex() + 1 callers.
      "_T0q2147483646_"sv,
      // EOF pushBack() loop in demangleFuncSpecParam 'p' specialization.
      "_T011r\x00\x1e_47418c0STSsSZTf2rpfp"sv,
      // 3-child AttachedMacroExpansion without attachedName (#586).
      "_T01 \xffSTMuSRSE5   \xff\xff\xff\xff\xff\xff\xff\xff"
      "fMr_"sv,
      "$s4main1AV5MacrofMr_"sv,
      // AnonymousDescriptor (MXY) with non-identifier discriminator.
      "$s1a1b1cMXYMXYTJrSpSrQri"sv,
      "$s4mainyMXYTJrSpSrQri"sv,
      // Signed int overflow in demangleMultiSubstitutions (RepeatCount + 27).
      "$s4mainA2147483647_"sv,
      "$s4mainA2147483621_"sv,
      // Signed int overflow in
      // demangleGenericSpecializationWithDroppedArguments (n + 1).
      "$s4main1_Tt2147483647_EAmDaAF"sv,
      // Signed int overflow in NodePrinter macro/closure (int)getIndex() + 1.
      "$s4main1AV5MacrofMr2147483646_"sv,
      "$s4main5MacrofMf2147483646_"sv,
      "$s4main5MacrofMu2147483646_"sv,
      "$s4mainyycfU2147483646_"sv,
      "$s4mainyycfu2147483646_"sv,
      // Failed remangle in setParentForOpaqueReturnTypeNodes and non-function
      // LabelList in popFunctionParamLabels / printFunctionType.
      "$s4_c`\xcaQri_T"sv,
      "$sySkySaSkGD"sv,
  };

  for (std::string_view symbol : kMalformedSymbols) {
    EXPECT_FALSE(
        bloaty::ItaniumDemangle(symbol, bloaty::DataSource::kShortSymbols)
            .empty());
    EXPECT_FALSE(
        bloaty::ItaniumDemangle(symbol, bloaty::DataSource::kFullSymbols)
            .empty());
  }

  EXPECT_EQ(
      bloaty::ItaniumDemangle("$s4main1aMXY", bloaty::DataSource::kFullSymbols),
      "anonymous descriptor main");
  EXPECT_EQ(bloaty::ItaniumDemangle("$s4main1AV5MacrofMr_",
                                    bloaty::DataSource::kFullSymbols),
            "memberAttribute macro @Macro expansion #1 in main.A");
  EXPECT_EQ(bloaty::ItaniumDemangle(
                "$s18macro_expand_peers1SV1f20addCompletionHandlerfMp_",
                bloaty::DataSource::kFullSymbols),
            "peer macro @addCompletionHandler expansion #1 of f in "
            "macro_expand_peers.S");
}

TEST(DemangleTest, NonNullTerminatedStringView) {
  const std::string storage = "_Z3fooiEXTRA";
  std::string_view slice(storage.data(), 7);
  EXPECT_EQ(bloaty::ItaniumDemangle(slice, bloaty::DataSource::kShortSymbols),
            "foo()");
  EXPECT_EQ(bloaty::ItaniumDemangle(slice, bloaty::DataSource::kFullSymbols),
            "foo(int)");
  std::vector<char> exact(slice.begin(), slice.end());
  EXPECT_EQ(
      bloaty::ItaniumDemangle(std::string_view(exact.data(), exact.size()),
                              bloaty::DataSource::kShortSymbols),
      "foo()");
  EXPECT_EQ(bloaty::ItaniumDemangle(std::string_view(),
                                    bloaty::DataSource::kShortSymbols),
            "");
}

TEST(ParseOptionsTest, VersionDoesNotExit) {
  std::vector<std::string> args = {"bloaty", "--version"};
  StrArr str_arr(args);
  int argc = static_cast<int>(args.size());
  char** argv = str_arr.get();
  bloaty::AnalysisOptions options;
  bloaty::OutputOptions output_options;
  std::string error = "stale error";

  testing::internal::CaptureStdout();
  bool ok = bloaty::ParseOptions(false, &argc, &argv, &options, &output_options,
                                 &error);
  fflush(stdout);
  std::string out = testing::internal::GetCapturedStdout();

  EXPECT_FALSE(ok);
  EXPECT_TRUE(error.empty());
  EXPECT_EQ(out, "Bloaty McBloatface 1.1\n");
}

TEST(ParseOptionsTest, DomainDoesNotLeakAcrossCalls) {
  const std::string file = "03-small-binary-that-crashed-inlines.bin";
  bloaty::MmapInputFileFactory factory;

  auto run_raw_map = [&](const std::vector<std::string>& args,
                         bloaty::ShowDomain expected_show,
                         std::string* captured_out) {
    StrArr str_arr(args);
    int argc = static_cast<int>(args.size());
    char** argv = str_arr.get();
    bloaty::AnalysisOptions options;
    bloaty::OutputOptions output_options;
    std::string error;

    ASSERT_TRUE(bloaty::ParseOptions(false, &argc, &argv, &options,
                                     &output_options, &error))
        << error;
    EXPECT_EQ(output_options.show, expected_show);

    bloaty::RollupOutput output;
    testing::internal::CaptureStdout();
    bool ok =
        bloaty::BloatyMain(options, factory, output_options, &output, &error);
    fflush(stdout);
    *captured_out = testing::internal::GetCapturedStdout();
    ASSERT_TRUE(ok) << error;
  };

  std::string vm_out;
  run_raw_map({"bloaty", "--domain=vm", "--raw-map", file},
              bloaty::ShowDomain::kShowVM, &vm_out);
  EXPECT_EQ(vm_out.find("FILE MAP:\n"), std::string::npos);
  EXPECT_NE(vm_out.find("VM MAP:\n"), std::string::npos);

  // Subsequent call without --domain must default back to showing both maps.
  std::string both_out;
  run_raw_map({"bloaty", "--raw-map", file}, bloaty::ShowDomain::kShowBoth,
              &both_out);
  EXPECT_NE(both_out.find("FILE MAP:\n"), std::string::npos);
  EXPECT_NE(both_out.find("VM MAP:\n"), std::string::npos);

  std::string file_out;
  run_raw_map({"bloaty", "--domain=file", "--raw-map", file},
              bloaty::ShowDomain::kShowFile, &file_out);
  EXPECT_NE(file_out.find("FILE MAP:\n"), std::string::npos);
  EXPECT_EQ(file_out.find("VM MAP:\n"), std::string::npos);
}

namespace {

using bloaty::MemoryInputFile;

class MapFileFactory final : public bloaty::InputFileFactory {
 public:
  MapFileFactory() = default;
  explicit MapFileFactory(std::map<std::string, std::string> files)
      : files(std::move(files)) {}
  std::unique_ptr<bloaty::InputFile> TryOpenFile(
      std::string_view filename, std::string* /*error*/) const override {
    std::string key(filename);
    opened.push_back(key);
    auto it = files.find(key);
    return it == files.end()
               ? nullptr
               : std::make_unique<MemoryInputFile>(it->second, filename);
  }
  std::map<std::string, std::string> files;
  mutable std::vector<std::string> opened;
};

void AppendLE32(std::string* out, uint32_t value) {
  for (int i = 0; i < 4; ++i) {
    out->push_back(static_cast<char>((value >> (8 * i)) & 0xff));
  }
}

// Minimal 64-bit Mach-O executable with a single LC_UUID load command.
// Pass uuid_cmdsize < 24 to make GetBuildId() fail on a truncated UUID.
std::string BuildMachOWithUuid(uint32_t uuid_cmdsize = 24) {
  std::string macho;
  AppendLE32(&macho, 0xfeedfacf);    // MH_MAGIC_64
  AppendLE32(&macho, 0x01000007);    // CPU_TYPE_X86_64
  AppendLE32(&macho, 3);             // cpusubtype
  AppendLE32(&macho, 2);             // MH_EXECUTE
  AppendLE32(&macho, 1);             // ncmds
  AppendLE32(&macho, uuid_cmdsize);  // sizeofcmds
  AppendLE32(&macho, 0);             // flags
  AppendLE32(&macho, 0);             // reserved
  AppendLE32(&macho, 0x1b);          // LC_UUID
  AppendLE32(&macho, uuid_cmdsize);  // cmdsize
  macho.append(uuid_cmdsize - 8, '\x42');
  return macho;
}

void AppendLE64(std::string* out, uint64_t value) {
  for (int i = 0; i < 8; ++i) {
    out->push_back(static_cast<char>((value >> (8 * i)) & 0xff));
  }
}

std::string BuildDwarf5Unit(uint8_t unit_type, std::optional<uint64_t> dwo_id,
                            std::string_view name) {
  std::string body;
  body.push_back(0x05);  // DWARF version 5 (little-endian).
  body.push_back(0x00);
  body.push_back(static_cast<char>(unit_type));
  body.push_back(0x08);  // address_size = 8.
  AppendLE32(&body, 0);  // debug_abbrev_offset = 0.
  if (dwo_id.has_value()) {
    AppendLE64(&body, *dwo_id);
  }
  body.push_back(0x01);  // abbrev code 1.
  body.append(name.data(), name.size());
  body.push_back('\0');

  std::string unit;
  AppendLE32(&unit, static_cast<uint32_t>(body.size()));
  unit.append(body);
  return unit;
}

std::string BuildDwarf4LineTable(const std::vector<uint8_t>& program) {
  std::string header;
  header.push_back(0x01);  // minimum_instruction_length = 1.
  header.push_back(0x01);  // maximum_operations_per_instruction = 1.
  header.push_back(0x01);  // default_is_stmt = 1.
  header.push_back(0x00);  // line_base = 0.
  header.push_back(0x01);  // line_range = 1.
  header.push_back(0x0d);  // opcode_base = 13.
  const uint8_t kStdLengths[12] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1};
  header.append(reinterpret_cast<const char*>(kStdLengths),
                sizeof(kStdLengths));
  header.push_back('\0');    // End of include_directories.
  header.append("a.cc", 5);  // Filename + NUL.
  header.push_back(0x00);    // directory_index = 0.
  header.push_back(0x00);    // modified_time = 0.
  header.push_back(0x00);    // file_size = 0.
  header.push_back('\0');    // End of file_names.

  std::string body;
  body.push_back(0x04);  // DWARF version 4 (little-endian).
  body.push_back(0x00);
  AppendLE32(&body, static_cast<uint32_t>(header.size()));
  body.append(header);
  body.append(reinterpret_cast<const char*>(program.data()), program.size());

  std::string table;
  AppendLE32(&table, static_cast<uint32_t>(body.size()));
  table.append(body);
  return table;
}

// |contents| must be shorter than 128 bytes, so that its size fits in one byte.
void AppendWasmSection(std::string* out, char id, std::string_view contents) {
  out->push_back(id);
  out->push_back(static_cast<char>(contents.size()));
  out->append(contents);
}

}  // namespace

TEST(RangeSinkTest, FileOffsetAndTranslateFileToVM) {
  const std::string file_storage = "abcdefgh";
  const std::string unrelated = "12345678";
  const std::string_view file_data = file_storage;

  bloaty::DualMap translator;
  translator.file_map.AddDualRange(0, 4, 0x1000, "head");
  translator.file_map.AddDualRange(7, 1, 0x1007, "tail");

  bloaty::TraceOptions options;
  MemoryInputFile file(file_data);
  bloaty::RangeSink sink(&file, options, bloaty::DataSource::kSections,
                         &translator);

  auto expect_translate_error = [](bloaty::RangeSink& s, const char* ptr,
                                   std::string_view expected_offset,
                                   std::string_view expected_contains) {
    try {
      (void)s.TranslateFileToVM(ptr);
      FAIL() << "Expected bloaty::Error";
    } catch (const bloaty::Error& err) {
      std::string_view msg(err.what());
      EXPECT_NE(msg.find(expected_offset), std::string_view::npos) << msg;
      EXPECT_NE(msg.find(expected_contains), std::string_view::npos) << msg;
    }
  };

  // First and last bytes are in range and translate via the file map.
  EXPECT_EQ(sink.TranslateFileToVM(file_data.data()), 0x1000ULL);
  EXPECT_EQ(sink.TranslateFileToVM(file_data.data() + file_data.size() - 1),
            0x1007ULL);

  // In-file unmapped byte reports contains: true with its true offset.
  expect_translate_error(sink, file_data.data() + 5, "file offset (5)",
                         "contains: true");

  // Out-of-file pointers must be rejected without subtracting file base.
  expect_translate_error(sink, file_data.data() + file_data.size(),
                         "file offset (0)", "contains: false");
  expect_translate_error(sink, unrelated.data(), "file offset (0)",
                         "contains: false");
  expect_translate_error(sink, nullptr, "file offset (0)", "contains: false");

  // AddFileRange accepts in-file slices and ignores unrelated or empty slices.
  bloaty::DualMap output;
  bloaty::NameMunger munger;
  sink.AddOutput(&output, &munger);
  sink.AddFileRange("test", "first", file_data.substr(0, 1));
  sink.AddFileRange("test", "last", file_data.substr(7, 1));
  sink.AddFileRange("test", "outside", unrelated);
  sink.AddFileRange("test", "end", file_data.substr(file_data.size(), 0));
  sink.AddFileRange("test", "null", std::string_view());
  std::string label;
  ASSERT_TRUE(output.file_map.TryGetLabel(0, &label));
  EXPECT_EQ(label, "first");
  ASSERT_TRUE(output.file_map.TryGetLabel(7, &label));
  EXPECT_EQ(label, "last");
  EXPECT_FALSE(output.file_map.TryGetLabel(1, &label));

  // Empty files (null and non-null data pointer) contain no pointers.
  bloaty::DualMap empty_translator;
  empty_translator.file_map.AddDualRange(0, 1, 0x2000, "zero");
  MemoryInputFile null_empty_file{std::string_view()};
  bloaty::RangeSink null_empty_sink(&null_empty_file, options,
                                    bloaty::DataSource::kSections,
                                    &empty_translator);
  expect_translate_error(null_empty_sink, nullptr, "file offset (0)",
                         "contains: false");
  expect_translate_error(null_empty_sink, unrelated.data(), "file offset (0)",
                         "contains: false");

  const char empty_buf[1] = {'x'};
  MemoryInputFile nonnull_empty_file(std::string_view(empty_buf, 0));
  bloaty::RangeSink nonnull_empty_sink(&nonnull_empty_file, options,
                                       bloaty::DataSource::kSections,
                                       &empty_translator);
  expect_translate_error(nonnull_empty_sink, empty_buf, "file offset (0)",
                         "contains: false");
  expect_translate_error(nonnull_empty_sink, nullptr, "file offset (0)",
                         "contains: false");
  expect_translate_error(nonnull_empty_sink, unrelated.data(),
                         "file offset (0)", "contains: false");
}

TEST(RangeSinkTest, TranslateVMToFileClampsToMappedRange) {
  const std::string file_storage = "0123456789abcdef";
  bloaty::DualMap translator;
  translator.vm_map.AddDualRange(0x1000, 4, 2, "mid");
  translator.vm_map.AddDualRange(0x1004, 4, 10, "next");
  translator.vm_map.AddDualRange(0x2000, 10, 12, "past_eof");
  translator.vm_map.AddDualRange(0x3000, 4, file_storage.size(), "at_eof");
  translator.vm_map.AddDualRange(0x4000, 4, file_storage.size() + 1, "oob");
  translator.vm_map.AddRange(0x5000, 4, "bss");

  MemoryInputFile file(file_storage);
  bloaty::RangeSink sink(&file, bloaty::TraceOptions{},
                         bloaty::DataSource::kSections, &translator);

  EXPECT_EQ(sink.TranslateVMToFile(0x1000), "2345");
  EXPECT_EQ(sink.TranslateVMToFile(0x1002), "45");
  EXPECT_EQ(sink.TranslateVMToFile(0x1004), "abcd");
  EXPECT_EQ(sink.TranslateVMToFile(0x2000), "cdef");
  EXPECT_EQ(sink.TranslateVMToFile(0x3000), "");
  EXPECT_THROW((void)sink.TranslateVMToFile(0x4000), bloaty::Error);
  EXPECT_THROW((void)sink.TranslateVMToFile(0x5000), bloaty::Error);
  EXPECT_THROW((void)sink.TranslateVMToFile(0x9000), bloaty::Error);
}

TEST(DwarfCUTest, CopyAndMovePreserveSkeleton) {
  using dwarf2reader::DW_AT_name;
  using dwarf2reader::DW_FORM_string;
  using dwarf2reader::DW_TAG_compile_unit;
  using dwarf2reader::DW_UT_compile;
  using dwarf2reader::DW_UT_skeleton;
  using dwarf2reader::DW_UT_split_compile;

  // A default-constructed CU resolves skeleton() to itself.
  bloaty::dwarf::CU default_cu;
  EXPECT_EQ(&default_cu.skeleton(), &default_cu);

  // Abbrev table: code 1 = DW_TAG_compile_unit, no children,
  // DW_AT_name (DW_FORM_string).
  const uint8_t kAbbrevBytes[] = {
      0x01, DW_TAG_compile_unit, 0x00, DW_AT_name, DW_FORM_string, 0x00, 0x00,
      0x00};
  const std::string_view abbrev(reinterpret_cast<const char*>(kAbbrevBytes),
                                sizeof(kAbbrevBytes));

  const std::string main_info =
      BuildDwarf5Unit(DW_UT_compile, std::nullopt, "main.cc");
  bloaty::dwarf::File main_file{};
  main_file.debug_abbrev = abbrev;
  main_file.debug_info = main_info;
  main_file.endian = bloaty::Endian::kLittle;

  bloaty::dwarf::InfoReader main_reader(main_file);
  auto original = std::make_unique<bloaty::dwarf::CU>();
  auto iter =
      main_reader.GetCUIter(bloaty::dwarf::InfoReader::Section::kDebugInfo);
  ASSERT_TRUE(iter.NextCU(main_reader, original.get()));
  ASSERT_EQ(&original->skeleton(), original.get());

  bloaty::dwarf::CU copied(*original);
  bloaty::dwarf::CU assigned;
  assigned = *original;
  bloaty::dwarf::CU moved(std::move(*original));
  original.reset();

  ASSERT_EQ(&copied.skeleton(), &copied);
  ASSERT_EQ(&assigned.skeleton(), &assigned);
  ASSERT_EQ(&moved.skeleton(), &moved);
  EXPECT_EQ(copied.skeleton().unit_name(), "main.cc");
  EXPECT_EQ(assigned.skeleton().unit_name(), "main.cc");
  EXPECT_EQ(moved.skeleton().unit_name(), "main.cc");

  // Reallocating a vector of CUs must leave every element self-referential.
  std::vector<bloaty::dwarf::CU> cus;
  cus.reserve(1);
  const bloaty::dwarf::CU* initial_data = nullptr;
  for (int i = 0; i < 8; ++i) {
    bloaty::dwarf::CU parsed;
    auto it =
        main_reader.GetCUIter(bloaty::dwarf::InfoReader::Section::kDebugInfo);
    ASSERT_TRUE(it.NextCU(main_reader, &parsed));
    cus.push_back(std::move(parsed));
    if (i == 0) {
      initial_data = cus.data();
    }
  }
  ASSERT_NE(cus.data(), initial_data);
  for (const auto& entry : cus) {
    ASSERT_EQ(&entry.skeleton(), &entry);
    EXPECT_EQ(entry.skeleton().unit_name(), "main.cc");
  }

  // Split-DWARF CUs preserve their external skeleton pointer across copy/move,
  // and clear it back to self when reused for a non-split CU.
  constexpr uint64_t kDwoId = 0x0102030405060708ULL;
  const std::string skel_info =
      BuildDwarf5Unit(DW_UT_skeleton, kDwoId, "skel.cc");
  bloaty::dwarf::File skel_file{};
  skel_file.debug_abbrev = abbrev;
  skel_file.debug_info = skel_info;
  skel_file.endian = bloaty::Endian::kLittle;
  bloaty::dwarf::InfoReader skel_reader(skel_file);
  bloaty::dwarf::CU skeleton_cu;
  auto skel_iter =
      skel_reader.GetCUIter(bloaty::dwarf::InfoReader::Section::kDebugInfo);
  ASSERT_TRUE(skel_iter.NextCU(skel_reader, &skeleton_cu));
  ASSERT_EQ(&skeleton_cu.skeleton(), &skeleton_cu);

  const std::string split_info =
      BuildDwarf5Unit(DW_UT_split_compile, kDwoId, "split.cc");
  bloaty::dwarf::File split_file{};
  split_file.debug_abbrev = abbrev;
  split_file.debug_info = split_info;
  split_file.endian = bloaty::Endian::kLittle;
  bloaty::dwarf::InfoReader split_reader(split_file, &skeleton_cu);
  auto split_original = std::make_unique<bloaty::dwarf::CU>();
  auto split_iter =
      split_reader.GetCUIter(bloaty::dwarf::InfoReader::Section::kDebugInfo);
  ASSERT_TRUE(split_iter.NextCU(split_reader, split_original.get()));
  ASSERT_EQ(&split_original->skeleton(), &skeleton_cu);

  bloaty::dwarf::CU split_copy(*split_original);
  bloaty::dwarf::CU split_moved(std::move(*split_original));
  split_original.reset();

  EXPECT_EQ(&split_copy.skeleton(), &skeleton_cu);
  EXPECT_EQ(&split_moved.skeleton(), &skeleton_cu);
  EXPECT_EQ(split_copy.unit_name(), "split.cc");
  EXPECT_EQ(split_copy.skeleton().unit_name(), "skel.cc");
  EXPECT_EQ(split_moved.skeleton().unit_name(), "skel.cc");

  auto reuse_iter =
      main_reader.GetCUIter(bloaty::dwarf::InfoReader::Section::kDebugInfo);
  ASSERT_TRUE(reuse_iter.NextCU(main_reader, &split_copy));
  EXPECT_EQ(&split_copy.skeleton(), &split_copy);
}

TEST(LineInfoReaderTest, UnknownExtendedOpcodeSkipLengthAndZeroLength) {
  using dwarf2reader::DW_LNE_end_sequence;
  using dwarf2reader::DW_LNE_set_address;
  using dwarf2reader::DW_LNS_copy;
  using dwarf2reader::DW_LNS_extended_op;

  auto run_program = [](const std::vector<uint8_t>& program,
                        uint64_t expected_addr) {
    const std::string table = BuildDwarf4LineTable(program);
    bloaty::dwarf::File file{};
    file.debug_line = table;
    file.endian = bloaty::Endian::kLittle;
    bloaty::dwarf::LineInfoReader reader(file);
    reader.SeekToOffset(0, /*address_size=*/4, /*str_offsets_base=*/0);
    ASSERT_TRUE(reader.ReadLineInfo());
    EXPECT_EQ(reader.lineinfo().address, expected_addr);
    EXPECT_FALSE(reader.lineinfo().end_sequence);
    ASSERT_TRUE(reader.ReadLineInfo());
    EXPECT_EQ(reader.lineinfo().address, expected_addr);
    EXPECT_TRUE(reader.lineinfo().end_sequence);
    EXPECT_FALSE(reader.ReadLineInfo());
  };

  // Unknown extended opcode with len == 1 (0 operand bytes).
  run_program({DW_LNS_extended_op, 1, 0x80, DW_LNS_extended_op, 5,
               DW_LNE_set_address, 0x00, 0x10, 0x00, 0x00, DW_LNS_copy,
               DW_LNS_extended_op, 1, DW_LNE_end_sequence},
              0x1000ULL);

  // Unknown extended opcode with len == 3 (2 operand bytes).
  run_program({DW_LNS_extended_op, 3, 0x81, 0xaa, 0xbb, DW_LNS_extended_op, 5,
               DW_LNE_set_address, 0x00, 0x20, 0x00, 0x00, DW_LNS_copy,
               DW_LNS_extended_op, 1, DW_LNE_end_sequence},
              0x2000ULL);

  // Unknown extended opcode with len == 1 right at EOF must not overrun.
  {
    const std::string table =
        BuildDwarf4LineTable({DW_LNS_extended_op, 1, 0x82});
    bloaty::dwarf::File file{};
    file.debug_line = table;
    file.endian = bloaty::Endian::kLittle;
    bloaty::dwarf::LineInfoReader reader(file);
    reader.SeekToOffset(0, /*address_size=*/4, /*str_offsets_base=*/0);
    EXPECT_FALSE(reader.ReadLineInfo());
  }

  // Extended opcode with len == 0 is invalid (length includes the opcode byte).
  for (uint8_t next_byte : {static_cast<uint8_t>(DW_LNE_end_sequence),
                            static_cast<uint8_t>(0x80)}) {
    const std::string table =
        BuildDwarf4LineTable({DW_LNS_extended_op, 0, next_byte});
    bloaty::dwarf::File file{};
    file.debug_line = table;
    file.endian = bloaty::Endian::kLittle;
    bloaty::dwarf::LineInfoReader reader(file);
    reader.SeekToOffset(0, /*address_size=*/4, /*str_offsets_base=*/0);
    EXPECT_THROW(reader.ReadLineInfo(), bloaty::Error);
  }
}

TEST(DisassembleTest, ReferenceScanRequiresX86_64) {
  EXPECT_TRUE(bloaty::CanDisassembleFindReferences(CS_ARCH_X86, CS_MODE_64));
  EXPECT_FALSE(bloaty::CanDisassembleFindReferences(CS_ARCH_X86, CS_MODE_32));
  EXPECT_FALSE(bloaty::CanDisassembleFindReferences(CS_ARCH_ARM64,
                                                    CS_MODE_LITTLE_ENDIAN));
}

// Uses an in-memory Mach-O with LC_UUID and a custom InputFileFactory to avoid
// creating paths past Windows MAX_PATH (tests/lit.cfg defines no POSIX gate).
TEST(DsymProbeTest, LongPathDoesNotThrowFilesystemError) {
  const std::string macho = BuildMachOWithUuid();

  const std::string long_name(300, 'b');
  MapFileFactory factory({{long_name, macho}, {"short", macho}});

  // Auto-load probe (TryAutoLoadDsym) silently ignores an unprobable path.
  {
    bloaty::AnalysisOptions options;
    options.filenames.push_back(long_name);
    options.data_sources.push_back("segments");
    bloaty::OutputOptions output_options;
    bloaty::RollupOutput output;
    std::string error;
    EXPECT_TRUE(
        bloaty::BloatyMain(options, factory, output_options, &output, &error))
        << error;
  }

  // Explicit --dsym with an unprobable bundle path returns a normal error.
  {
    bloaty::AnalysisOptions options;
    options.filenames.push_back("short");
    options.dsym_paths.push_back(long_name);
    options.data_sources.push_back("segments");
    bloaty::OutputOptions output_options;
    bloaty::RollupOutput output;
    std::string error;
    EXPECT_FALSE(
        bloaty::BloatyMain(options, factory, output_options, &output, &error));
    EXPECT_NE(error.find("couldn't open"), std::string::npos) << error;
  }

  // Explicit --dsym bundle directory skips an unprobable internal binary path.
  {
    bloaty::AnalysisOptions options;
    options.filenames.push_back(long_name);
    options.dsym_paths.push_back(".");
    options.data_sources.push_back("segments");
    bloaty::OutputOptions output_options;
    bloaty::RollupOutput output;
    std::string error;
    EXPECT_TRUE(
        bloaty::BloatyMain(options, factory, output_options, &output, &error))
        << error;
  }
}

TEST(ConfigProtoTest, RepeatedFieldsAppendInOrder) {
  bloaty::AnalysisOptions options;
  ASSERT_TRUE(bloaty::MergeConfigText(R"(
    filename: "a.bin"
    base_filename: "base_a.bin"
    debug_filename: "a.debug"
    source_map: "id1=a.map"
    dsym_path: "a.dSYM"
    data_source: "segments"
    custom_data_source {
      name: "c1"
      base_data_source: "sections"
      rewrite { pattern: "^\\.text" replacement: "code" }
      rewrite { pattern: "^\\.data" replacement: "data" }
    }
  )",
                                      &options));
  ASSERT_TRUE(bloaty::MergeConfigText(R"(
    filename: "b.bin"
    base_filename: "base_b.bin"
    debug_filename: "b.debug"
    source_map: "id2=b.map"
    dsym_path: "b.dSYM"
    data_source: "c1"
    custom_data_source {
      name: "c2"
      base_data_source: "shortsymbols"
      rewrite { pattern: "^foo::" replacement: "foo" }
    }
  )",
                                      &options));

  EXPECT_EQ(options.filenames, (std::vector<std::string>{"a.bin", "b.bin"}));
  EXPECT_EQ(options.base_filenames,
            (std::vector<std::string>{"base_a.bin", "base_b.bin"}));
  EXPECT_EQ(options.debug_filenames,
            (std::vector<std::string>{"a.debug", "b.debug"}));
  EXPECT_EQ(options.source_maps,
            (std::vector<std::string>{"id1=a.map", "id2=b.map"}));
  EXPECT_EQ(options.dsym_paths, (std::vector<std::string>{"a.dSYM", "b.dSYM"}));
  EXPECT_EQ(options.data_sources, (std::vector<std::string>{"segments", "c1"}));
  ASSERT_EQ(options.custom_data_sources.size(), 2u);
  EXPECT_EQ(options.custom_data_sources[0].name, "c1");
  EXPECT_EQ(options.custom_data_sources[0].base_data_source, "sections");
  ASSERT_EQ(options.custom_data_sources[0].rewrites.size(), 2u);
  EXPECT_EQ(options.custom_data_sources[0].rewrites[0].pattern, "^\\.text");
  EXPECT_EQ(options.custom_data_sources[0].rewrites[0].replacement, "code");
  EXPECT_EQ(options.custom_data_sources[0].rewrites[1].pattern, "^\\.data");
  EXPECT_EQ(options.custom_data_sources[0].rewrites[1].replacement, "data");
  EXPECT_EQ(options.custom_data_sources[1].name, "c2");
  EXPECT_EQ(options.custom_data_sources[1].base_data_source, "shortsymbols");
  ASSERT_EQ(options.custom_data_sources[1].rewrites.size(), 1u);
  EXPECT_EQ(options.custom_data_sources[1].rewrites[0].pattern, "^foo::");
  EXPECT_EQ(options.custom_data_sources[1].rewrites[0].replacement, "foo");
}

TEST(ConfigProtoTest, OmittedSingularFieldsPreservePriorValues) {
  bloaty::AnalysisOptions options;
  options.rollup.max_rows_per_level = 5;
  options.rollup.sort_by = bloaty::SortBy::kVMSize;
  options.rollup.source_filter = "foo";
  options.demangle = bloaty::DemangleMode::kFull;
  options.disassemble_function = "bar";
  options.dump_raw_map = true;
  options.trace.verbose_level = 2;
  options.trace.debug_vmaddr = 0x1000;
  options.trace.debug_fileoff = 0x200;

  ASSERT_TRUE(bloaty::MergeConfigText(R"(filename: "a.bin")", &options));

  EXPECT_EQ(options.rollup.max_rows_per_level, 5);
  EXPECT_EQ(options.rollup.sort_by, bloaty::SortBy::kVMSize);
  EXPECT_EQ(options.rollup.source_filter, "foo");
  EXPECT_EQ(options.demangle, bloaty::DemangleMode::kFull);
  EXPECT_EQ(options.disassemble_function, "bar");
  EXPECT_TRUE(options.dump_raw_map);
  EXPECT_EQ(options.trace.verbose_level, 2);
  EXPECT_EQ(options.trace.debug_vmaddr, 0x1000ULL);
  EXPECT_EQ(options.trace.debug_fileoff, 0x200ULL);
}

TEST(ConfigProtoTest, ExplicitDefaultsOverwriteAndEngageOptional) {
  bloaty::AnalysisOptions options;
  options.rollup.max_rows_per_level = 5;
  options.rollup.sort_by = bloaty::SortBy::kVMSize;
  options.demangle = bloaty::DemangleMode::kNone;
  options.dump_raw_map = true;
  options.trace.verbose_level = 3;

  ASSERT_TRUE(bloaty::MergeConfigText(R"(
    sort_by: SORTBY_BOTH
    dump_raw_map: false
    max_rows_per_level: 20
    demangle: DEMANGLE_SHORT
    verbose_level: 0
  )",
                                      &options));

  ASSERT_TRUE(options.rollup.sort_by.has_value());
  EXPECT_EQ(*options.rollup.sort_by, bloaty::SortBy::kBoth);
  EXPECT_FALSE(options.dump_raw_map);
  EXPECT_EQ(options.rollup.max_rows_per_level, 20);
  EXPECT_EQ(options.demangle, bloaty::DemangleMode::kShort);
  EXPECT_EQ(options.trace.verbose_level, 0);

  // Explicit sort_by: SORTBY_BOTH must prevent --domain=vm from overriding it.
  std::vector<std::string> args = {"bloaty", "--domain=vm", "a.bin"};
  StrArr str_arr(args);
  int argc = static_cast<int>(args.size());
  char** argv = str_arr.get();
  bloaty::OutputOptions output_options;
  std::string error;
  ASSERT_TRUE(bloaty::ParseOptions(false, &argc, &argv, &options,
                                   &output_options, &error))
      << error;
  EXPECT_EQ(output_options.show, bloaty::ShowDomain::kShowVM);
  EXPECT_EQ(options.rollup.sort_by, bloaty::SortBy::kBoth);
}

TEST(ConfigProtoTest, MaxRowsZeroAndNegative) {
  bloaty::AnalysisOptions options;
  ASSERT_TRUE(bloaty::MergeConfigText("max_rows_per_level: 0", &options));
  EXPECT_EQ(options.rollup.max_rows_per_level,
            std::numeric_limits<int64_t>::max());

  ASSERT_TRUE(bloaty::MergeConfigText("max_rows_per_level: -7", &options));
  EXPECT_EQ(options.rollup.max_rows_per_level, -7);
}

TEST(ConfigProtoTest, DuplicateSingularFieldUsesLastValue) {
  bloaty::AnalysisOptions options;
  ASSERT_TRUE(bloaty::MergeConfigText(R"(
    max_rows_per_level: 10
    max_rows_per_level: 42
    sort_by: SORTBY_VMSIZE
    sort_by: SORTBY_FILESIZE
    demangle: DEMANGLE_FULL
    demangle: DEMANGLE_NONE
    debug_vmaddr: 0x100
    debug_vmaddr: 0x200
    debug_fileoff: 0x10
    debug_fileoff: 0x20
  )",
                                      &options));

  EXPECT_EQ(options.rollup.max_rows_per_level, 42);
  EXPECT_EQ(options.rollup.sort_by, bloaty::SortBy::kFileSize);
  EXPECT_EQ(options.demangle, bloaty::DemangleMode::kNone);
  EXPECT_EQ(options.trace.debug_vmaddr, 0x200ULL);
  EXPECT_EQ(options.trace.debug_fileoff, 0x20ULL);
}

TEST(ConfigProtoTest, ExplicitEmptyStringsEngageOptionals) {
  bloaty::AnalysisOptions options;
  ASSERT_TRUE(bloaty::MergeConfigText(R"(
    source_filter: ""
    disassemble_function: ""
  )",
                                      &options));

  ASSERT_TRUE(options.rollup.source_filter.has_value());
  EXPECT_TRUE(options.rollup.source_filter->empty());
  ASSERT_TRUE(options.disassemble_function.has_value());
  EXPECT_TRUE(options.disassemble_function->empty());
}

TEST(ConfigProtoTest, InvalidSyntaxLeavesOptionsUnchanged) {
  bloaty::AnalysisOptions options;
  options.filenames.push_back("keep.bin");
  options.rollup.max_rows_per_level = 12;
  options.dump_raw_map = false;

  EXPECT_FALSE(bloaty::MergeConfigText(R"(
    filename: "discard.bin"
    max_rows_per_level: 99
    dump_raw_map: true
    not_a_real_field: 123
  )",
                                       &options));

  EXPECT_EQ(options.filenames, (std::vector<std::string>{"keep.bin"}));
  EXPECT_EQ(options.rollup.max_rows_per_level, 12);
  EXPECT_FALSE(options.dump_raw_map);
}

TEST(InputFileFactoryTest, TryOpenFile) {
  bloaty::MmapInputFileFactory mmap_factory;
  std::unique_ptr<bloaty::InputFile> file;
  EXPECT_NO_THROW(
      file = mmap_factory.TryOpenFile("nonexistent_bloaty_test_file.bin"));
  EXPECT_EQ(file, nullptr);

  std::string error;
  EXPECT_NO_THROW(file = mmap_factory.TryOpenFile(
                      "nonexistent_bloaty_test_file.bin", &error));
  EXPECT_EQ(file, nullptr);
  EXPECT_FALSE(error.empty());

  const std::string long_name(300, 'x');
  error.clear();
  EXPECT_NO_THROW(file = mmap_factory.TryOpenFile(long_name, &error));
  EXPECT_EQ(file, nullptr);
  EXPECT_FALSE(error.empty());
}

TEST(InputFileFactoryTest, RangeSinkRoutesDwoOpens) {
  MemoryInputFile input("main");
  bloaty::TraceOptions trace;
  bloaty::RangeSink no_factory(&input, trace, bloaty::DataSource::kCompileUnits,
                               nullptr);
  EXPECT_EQ(no_factory.file_factory(), nullptr);

  MapFileFactory factory;
  bloaty::RangeSink with_factory(
      &input, trace, bloaty::DataSource::kCompileUnits, nullptr, &factory);
  EXPECT_EQ(with_factory.file_factory(), &factory);

  // Abbrev 1: DW_TAG_compile_unit (no children), DW_AT_GNU_dwo_name (string).
  const std::string abbrev("\x01\x11\x00\xb0\x42\x08\x00\x00\x00", 9);
  std::string info_body("\x04\x00\x00\x00\x00\x00\x08\x01", 8);
  info_body.append("missing.dwo\0", 12);
  std::string info;
  AppendLE32(&info, static_cast<uint32_t>(info_body.size()));
  info.append(info_body);
  bloaty::dwarf::File dwarf{};
  dwarf.debug_abbrev = abbrev;
  dwarf.debug_info = info;
  dwarf.file = &input;
  dwarf.endian = bloaty::Endian::kLittle;

  bloaty::DualMap symbol_map;
  testing::internal::CaptureStderr();
  bloaty::ReadDWARFCompileUnits(dwarf, symbol_map, &no_factory);
  EXPECT_TRUE(testing::internal::GetCapturedStderr().empty());

  testing::internal::CaptureStderr();
  bloaty::ReadDWARFCompileUnits(dwarf, symbol_map, &with_factory);
  EXPECT_NE(testing::internal::GetCapturedStderr().find("missing.dwo"),
            std::string::npos);
  EXPECT_EQ(factory.opened, (std::vector<std::string>{"missing.dwo"}));
}

TEST(TryOpenTest, TruncatedMagicReturnsNull) {
  using std::string_view_literals::operator""sv;
  for (std::string_view data : {""sv, "abc"sv, "!<arch>"sv}) {
    std::unique_ptr<bloaty::InputFile> file =
        std::make_unique<MemoryInputFile>(data);
    std::unique_ptr<bloaty::ObjectFile> obj;
    EXPECT_NO_THROW(obj = bloaty::TryOpenELFFile(file));
    EXPECT_EQ(obj, nullptr);
    EXPECT_NE(file, nullptr);
  }
  for (std::string_view data : {""sv, "\xfe"sv, "\xfe\xed\xfa"sv}) {
    std::unique_ptr<bloaty::InputFile> file =
        std::make_unique<MemoryInputFile>(data);
    std::unique_ptr<bloaty::ObjectFile> obj;
    EXPECT_NO_THROW(obj = bloaty::TryOpenMachOFile(file));
    EXPECT_EQ(obj, nullptr);
    EXPECT_NE(file, nullptr);
  }
  for (std::string_view data :
       {""sv, "\0as"sv, "\0asm"sv, "\0asm\x01\x00\x00"sv}) {
    std::unique_ptr<bloaty::InputFile> file =
        std::make_unique<MemoryInputFile>(data);
    std::unique_ptr<bloaty::ObjectFile> obj;
    EXPECT_NO_THROW(obj = bloaty::TryOpenWebAssemblyFile(file));
    EXPECT_EQ(obj, nullptr);
    EXPECT_NE(file, nullptr);
  }
}

TEST(ScanObjectFileTest, MatchesBloatyMain) {
  using bloaty::DataSource;
  // Valid Wasm header (8B) + custom section "abc" (6B).
  const std::string wasm(
      "\0asm\x01\0\0\0\x00\x04\x03"
      "abc",
      14);
  std::unique_ptr<bloaty::InputFile> in =
      std::make_unique<MemoryInputFile>(wasm, "mem");
  auto file = bloaty::TryOpenObjectFile(in);
  ASSERT_NE(file, nullptr);

  bloaty::RollupOutput scan_out, main_out;
  const DataSource sections[] = {DataSource::kSections};
  bloaty::ScanObjectFile(*file, sections, &scan_out);
  scan_out.AddDataSourceName("sections");

  MapFileFactory factory({{"mem", wasm}});
  bloaty::AnalysisOptions opts;
  opts.filenames = {"mem"};
  opts.data_sources = {"sections"};
  std::string err;
  ASSERT_TRUE(bloaty::BloatyMain(opts, factory, bloaty::OutputOptions(),
                                 &main_out, &err))
      << err;

  auto format = [](bloaty::RollupOutput& out) {
    std::ostringstream ss;
    out.Print(bloaty::OutputOptions(), &ss);
    return ss.str();
  };
  EXPECT_EQ(format(scan_out), format(main_out));

  const DataSource unsupported[] = {DataSource::kArchs};
  bloaty::RollupOutput err_out;
  EXPECT_THROW(bloaty::ScanObjectFile(*file, unsupported, &err_out),
               bloaty::Error);
}

TEST(ObjectFileTest, SupportsDataSourceContract) {
  using bloaty::DataSource;
  using std::string_view_literals::operator""sv;
  auto open = [](std::string_view data) {
    std::unique_ptr<bloaty::InputFile> in =
        std::make_unique<MemoryInputFile>(data);
    return bloaty::TryOpenObjectFile(in);
  };

  auto ar = open("!<arch>\n"sv);
  ASSERT_NE(ar, nullptr);
  EXPECT_TRUE(ar->SupportsDataSource(DataSource::kArchiveMembers));
  EXPECT_FALSE(ar->SupportsDataSource(DataSource::kCompileUnits));
  EXPECT_FALSE(ar->SupportsDataSource(DataSource::kArchs));
  EXPECT_NO_THROW(ar->CheckSupported(DataSource::kArchiveMembers));
  EXPECT_THROW(ar->CheckSupported(DataSource::kArchs), bloaty::Error);

  auto fat_macho = open("\xca\xfe\xba\xbe\0\0\0\0"sv);
  ASSERT_NE(fat_macho, nullptr);
  EXPECT_TRUE(fat_macho->SupportsDataSource(DataSource::kArchs));
  EXPECT_TRUE(fat_macho->SupportsDataSource(DataSource::kCompileUnits));
  EXPECT_FALSE(fat_macho->SupportsDataSource(DataSource::kArchiveMembers));

  auto wasm = open("\0asm\x01\0\0\0"sv);
  ASSERT_NE(wasm, nullptr);
  EXPECT_FALSE(wasm->SupportsDataSource(DataSource::kCompileUnits));

  std::unique_ptr<bloaty::InputFile> sm_in =
      std::make_unique<MemoryInputFile>("{}");
  auto sm = bloaty::TryOpenSourceMapFile(sm_in, "");
  ASSERT_NE(sm, nullptr);
  EXPECT_FALSE(sm->SupportsDataSource(DataSource::kSegments));
  wasm->set_debug_file(sm.get());
  EXPECT_TRUE(wasm->SupportsDataSource(DataSource::kCompileUnits));
  EXPECT_TRUE(wasm->SupportsDataSource(DataSource::kInlines));
}

TEST(SingleOpenTest, OpensOnceAndProbesDsymOnlyForMachO) {
  auto run = [](const MapFileFactory& factory, const char* filename) {
    bloaty::AnalysisOptions options;
    options.filenames.push_back(filename);
    options.data_sources.push_back("segments");
    bloaty::RollupOutput output;
    std::string error;
    EXPECT_TRUE(bloaty::BloatyMain(options, factory, bloaty::OutputOptions(),
                                   &output, &error))
        << error;
  };

  // Non-Mach-O input: opened once, no .dSYM probe.
  MapFileFactory wasm({{"in.wasm", std::string("\0asm\x01\0\0\0", 8)}});
  run(wasm, "in.wasm");
  EXPECT_EQ(wasm.opened, (std::vector<std::string>{"in.wasm"}));

  const std::string dsym = (std::filesystem::path("app.dSYM") / "Contents" /
                            "Resources" / "DWARF" / "app")
                               .string();

  // Mach-O without .dSYM: 1 open, 1 probe, truncated LC_UUID not parsed.
  MapFileFactory macho_no_dsym(
      {{"app", BuildMachOWithUuid(/*uuid_cmdsize=*/12)}});
  run(macho_no_dsym, "app");
  EXPECT_EQ(macho_no_dsym.opened, (std::vector<std::string>{"app", dsym}));

  // Mach-O with matching .dSYM: each opened once (no re-opens).
  const std::string macho = BuildMachOWithUuid();
  MapFileFactory macho_with_dsym({{"app", macho}, {dsym, macho}});
  run(macho_with_dsym, "app");
  EXPECT_EQ(macho_with_dsym.opened, (std::vector<std::string>{"app", dsym}));
}

// In-memory Mach-O because yaml2obj pads LC_SEGMENT_64 to filesize.
TEST(MachOSectionOffsetTest, ResolvesWrappedOffsetsOver4GiB) {
  auto run = [](uint64_t vmaddr, uint64_t fileoff, uint64_t filesize,
                uint64_t sec_addr, uint32_t sec_off) {
    std::string macho;
    // mach_header_64 (32B) + LC_SEGMENT_64 (72B, maxprot=0) + section_64 (80B).
    for (uint32_t w :
         {0xfeedfacfu, 0x0100000cu, 0u, 2u, 1u, 152u, 0u, 0u, 0x19u, 152u}) {
      AppendLE32(&macho, w);
    }
    macho.append("__DWARF\0\0\0\0\0\0\0\0\0", 16);
    for (uint64_t q : {vmaddr, filesize, fileoff, filesize}) {
      AppendLE64(&macho, q);
    }
    for (uint32_t w : {0u, 0u, 1u, 0u}) {
      AppendLE32(&macho, w);
    }
    macho.append("__debug_abbrev\0\0__DWARF\0\0\0\0\0\0\0\0\0", 32);
    AppendLE64(&macho, sec_addr);
    AppendLE64(&macho, 16);
    AppendLE32(&macho, sec_off);
    macho.resize(0x100, '\0');

    std::unique_ptr<bloaty::InputFile> in =
        std::make_unique<MemoryInputFile>(macho);
    auto obj = bloaty::TryOpenObjectFile(in);
    ASSERT_NE(obj, nullptr);
    bloaty::DualMap base, out;
    base.file_map.AddRange(0, macho.size(), "[Unmapped]");
    bloaty::NameMunger munger;
    bloaty::RangeSink sink(&obj->file_data(), bloaty::TraceOptions{},
                           bloaty::DataSource::kSections, &base);
    sink.AddOutput(&out, &munger);
    obj->ProcessFile({&sink});
  };

  constexpr uint64_t k4GiB = uint64_t{1} << 32;
  constexpr uint32_t kOff = 0xc0;  // In-bounds of the 0x100-byte buffer.
  EXPECT_NO_THROW(run(0x1000, kOff, 0x20, 0x1000, kOff));
  EXPECT_THROW(run(0x1000, kOff, k4GiB + 0x100, k4GiB + 0x1000, kOff),
               bloaty::Error);
  EXPECT_THROW(run(0x1000, kOff, 2 * k4GiB + 0x100, 2 * k4GiB + 0x1000, kOff),
               bloaty::Error);
  EXPECT_THROW(run(0x1000, k4GiB, 0x100, 0x1000, 0), bloaty::Error);
  // Mismatched low 32 bits, rel >= filesize, addr < vmaddr, and overflow fall
  // back to the in-bounds sec_off.
  EXPECT_NO_THROW(run(0x1000, kOff, k4GiB + 0x100, k4GiB + 0x1000, 0));
  EXPECT_NO_THROW(run(0x1000, kOff, k4GiB, k4GiB + 0x1000, kOff));
  EXPECT_NO_THROW(run(0x2000, kOff, k4GiB + 0x100, 0x1000, kOff));
  EXPECT_NO_THROW(
      run(0x1000, UINT64_MAX - 0xff, k4GiB + 0x200, k4GiB + 0x11c0, kOff));
}

// In-memory WebAssembly because yaml2obj only writes single-byte value types.
TEST(WasmImportTest, ReadsReferenceTypesAnd64BitLimits) {
  using std::string_view_literals::operator""sv;
  const std::pair<const char*, std::string_view> kImports[] = {
      {"(global externref)", "\x03\x6f\x00"sv},
      {"(global (ref extern))", "\x03\x64\x6f\x00"sv},
      {"(global (mut (ref null 200)))", "\x03\x63\xc8\x01\x01"sv},
      {"(table 1 (ref null 0))", "\x01\x63\x00\x00\x01"sv},
      {"(table i64 1 funcref)", "\x01\x70\x04\x01"sv},
      {"(memory 1 2 shared)", "\x02\x03\x01\x02"sv},
      {"(memory i64 1)", "\x02\x04\x01"sv},
      {"(memory i64 1 2)", "\x02\x05\x01\x02"sv},
  };
  for (const auto& [text, type] : kImports) {
    SCOPED_TRACE(text);

    // The import above, then a function.  If the first one isn't read to its
    // end, the function isn't counted.
    std::string imports("\x02\x01m\x01x"sv);
    imports.append(type).append("\x01m\x01y\0\0"sv);

    // The function in the code section comes after the imported one, so it has
    // index 1, which is called "main" in the name section.
    std::string wasm("\0asm\x01\0\0\0"sv);
    AppendWasmSection(&wasm, 2, imports);
    AppendWasmSection(&wasm, 10, "\x01\x02\x00\x0b"sv);
    const uint64_t main_end = wasm.size();
    AppendWasmSection(&wasm, 0, "\x04name\x01\x07\x01\x01\x04main"sv);

    std::unique_ptr<bloaty::InputFile> in =
        std::make_unique<MemoryInputFile>(wasm);
    auto obj = bloaty::TryOpenObjectFile(in);
    ASSERT_NE(obj, nullptr);
    bloaty::DualMap out;
    bloaty::NameMunger munger;
    bloaty::RangeSink sink(&obj->file_data(), bloaty::TraceOptions{},
                           bloaty::DataSource::kRawSymbols,
                           /*translator=*/nullptr);
    sink.AddOutput(&out, &munger);
    EXPECT_NO_THROW(obj->ProcessFile({&sink}));

    std::string label;
    EXPECT_TRUE(out.file_map.TryGetLabel(main_end - 1, &label));
    EXPECT_EQ(label, "main");
  }
}

TEST(CheckedMathTest, AddAndMulOverflow) {
  EXPECT_EQ(bloaty::CheckedAdd(uint64_t{10}, uint64_t{20}), 30u);
  EXPECT_EQ(bloaty::CheckedAdd(UINT64_MAX, uint64_t{0}), UINT64_MAX);
  EXPECT_THROW(bloaty::CheckedAdd(UINT64_MAX, uint64_t{1}), bloaty::Error);
  EXPECT_THROW(bloaty::CheckedAdd(uint64_t{1} << 63, uint64_t{1} << 63),
               bloaty::Error);

  int64_t accum = INT64_MAX - 5;
  bloaty::CheckedAdd(&accum, 5);
  EXPECT_EQ(accum, INT64_MAX);
  EXPECT_THROW(bloaty::CheckedAdd(&accum, 1), bloaty::Error);
  accum = INT64_MIN + 5;
  bloaty::CheckedAdd(&accum, -5);
  EXPECT_EQ(accum, INT64_MIN);
  EXPECT_THROW(bloaty::CheckedAdd(&accum, -1), bloaty::Error);

  EXPECT_EQ(bloaty::CheckedMul(uint64_t{0}, UINT64_MAX), 0u);
  EXPECT_EQ(bloaty::CheckedMul(UINT64_MAX, uint64_t{1}), UINT64_MAX);
  EXPECT_EQ(bloaty::CheckedMul(uint64_t{1} << 32, (uint64_t{1} << 32) - 1),
            UINT64_MAX - ((uint64_t{1} << 32) - 1));
  EXPECT_THROW(bloaty::CheckedMul(uint64_t{1} << 32, uint64_t{1} << 32),
               bloaty::Error);
  EXPECT_THROW(bloaty::CheckedMul(UINT64_MAX, uint64_t{2}), bloaty::Error);
}

TEST(StringUtilTest, ParseInt) {
  int64_t s = 0;
  EXPECT_TRUE(bloaty::ParseInt("42", &s));
  EXPECT_EQ(s, 42);
  EXPECT_TRUE(bloaty::ParseInt(" \t\r\n+123\v\f ", &s));
  EXPECT_EQ(s, 123);
  EXPECT_TRUE(bloaty::ParseInt("  -456\t", &s));
  EXPECT_EQ(s, -456);
  EXPECT_TRUE(bloaty::ParseInt("-9223372036854775808", &s));
  EXPECT_EQ(s, INT64_MIN);
  EXPECT_TRUE(bloaty::ParseInt("9223372036854775807", &s));
  EXPECT_EQ(s, INT64_MAX);
  EXPECT_FALSE(bloaty::ParseInt("9223372036854775808", &s));
  EXPECT_FALSE(bloaty::ParseInt("-9223372036854775809", &s));

  uint64_t u = 0;
  EXPECT_TRUE(bloaty::ParseInt("0", &u));
  EXPECT_EQ(u, 0u);
  EXPECT_TRUE(bloaty::ParseInt(" +18446744073709551615 ", &u));
  EXPECT_EQ(u, UINT64_MAX);
  EXPECT_FALSE(bloaty::ParseInt("18446744073709551616", &u));
  EXPECT_FALSE(bloaty::ParseInt("-1", &u));
  EXPECT_FALSE(bloaty::ParseInt("-0", &u));

  for (std::string_view bad :
       {"", "   ", "+", "-", "+-5", "+ 5", "- 5", "abc", "12x", "12 34"}) {
    EXPECT_FALSE(bloaty::ParseInt(bad, &s)) << bad;
    EXPECT_FALSE(bloaty::ParseInt(bad, &u)) << bad;
  }
}

TEST(StringUtilTest, SplitString) {
  using Vec = std::vector<std::string>;
  EXPECT_EQ(bloaty::SplitString("", ','), (Vec{""}));
  EXPECT_EQ(bloaty::SplitString("abc", ','), (Vec{"abc"}));
  EXPECT_EQ(bloaty::SplitString("a,b,c", ','), (Vec{"a", "b", "c"}));
  EXPECT_EQ(bloaty::SplitString("a,,b", ','), (Vec{"a", "", "b"}));
  EXPECT_EQ(bloaty::SplitString(",a,", ','), (Vec{"", "a", ""}));
  EXPECT_EQ(bloaty::SplitString(",", ','), (Vec{"", ""}));
}

TEST(StringUtilTest, JoinStrings) {
  using Vec = std::vector<std::string>;
  EXPECT_EQ(bloaty::JoinStrings(Vec{}, ", "), "");
  EXPECT_EQ(bloaty::JoinStrings(Vec{"only"}, ", "), "only");
  EXPECT_EQ(bloaty::JoinStrings(Vec{"a", "b", "c"}, ","), "a,b,c");
  EXPECT_EQ(bloaty::JoinStrings(Vec{"a", "", "c"}, ", "), "a, , c");
  const std::string arr[] = {"a", "b"};
  EXPECT_EQ(bloaty::JoinStrings(arr, ""), "ab");
}

TEST(StringUtilTest, Substitute) {
  EXPECT_EQ(bloaty::Substitute("plain text"), "plain text");
  EXPECT_EQ(bloaty::Substitute("100$$ $$0"), "100$ $0");
  EXPECT_EQ(bloaty::Substitute("$1-$0-$1", "a", std::string("b")), "b-a-b");
  EXPECT_EQ(
      bloaty::Substitute("$0$1$2$3$4$5$6$7$8$9", 0, 1, 2, 3, 4, 5, 6, 7, 8, 9),
      "0123456789");
  EXPECT_EQ(bloaty::Substitute("c=$0 u8=$1 s8=$2", 'A', uint8_t{65},
                               static_cast<signed char>(-5)),
            "c=A u8=65 s8=-5");
  EXPECT_EQ(bloaty::Substitute("$0/$1", true, false), "true/false");
  EXPECT_EQ(bloaty::Substitute("$0 $1 $2 $3", INT64_MIN, INT64_MAX, UINT64_MAX,
                               static_cast<unsigned long>(42)),
            "-9223372036854775808 9223372036854775807 18446744073709551615 42");
  const char* null_str = nullptr;
  char mut_buf[] = "mut";
  EXPECT_EQ(bloaty::Substitute(""), "");
  EXPECT_EQ(bloaty::Substitute("[$0][$1][$2]", null_str, mut_buf,
                               std::string_view("sv")),
            "[][mut][sv]");
  EXPECT_EQ(bloaty::Substitute("$0/$1", static_cast<short>(-7),
                               static_cast<unsigned short>(65535)),
            "-7/65535");
}
