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
#include <string>
#include <string_view>
#include <vector>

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
  };

  for (std::string_view symbol : kMalformedSymbols) {
    EXPECT_FALSE(
        bloaty::ItaniumDemangle(symbol, bloaty::DataSource::kShortSymbols)
            .empty());
    EXPECT_FALSE(
        bloaty::ItaniumDemangle(symbol, bloaty::DataSource::kFullSymbols)
            .empty());
  }
}

TEST(ParseOptionsTest, VersionDoesNotExit) {
  std::vector<std::string> args = {"bloaty", "--version"};
  StrArr str_arr(args);
  int argc = static_cast<int>(args.size());
  char** argv = str_arr.get();
  bloaty::Options options;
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
    bloaty::Options options;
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
