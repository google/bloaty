// Copyright 2026 Google Inc. All Rights Reserved.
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

#ifndef BLOATY_OPTIONS_H_
#define BLOATY_OPTIONS_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace bloaty {

enum class DataSource {
  kArchiveMembers,
  kCompileUnits,
  kInlines,
  kInputFiles,
  kRawRanges,
  kSections,
  kSegments,
  kArchs,

  // We always set this to one of the concrete symbol types below before
  // setting it on a sink.
  kSymbols,

  kRawSymbols,
  kFullSymbols,
  kShortSymbols
};

struct DataSourceDefinition {
  DataSource number;
  const char* name;
  const char* description;
};

std::span<const DataSourceDefinition> BuiltInDataSources();

enum class DemangleMode {
  kShort,
  kFull,
  kNone,
};

enum class SortBy {
  kBoth,
  kVMSize,
  kFileSize,
};

struct TraceOptions {
  int verbose_level = 0;
  std::optional<uint64_t> debug_vmaddr;
  std::optional<uint64_t> debug_fileoff;
};

struct RollupOptions {
  int64_t max_rows_per_level = 20;
  std::optional<SortBy> sort_by;
  std::optional<std::string> source_filter;

  SortBy effective_sort_by() const { return sort_by.value_or(SortBy::kBoth); }
};

struct RewriteRule {
  std::string pattern;
  std::string replacement;
};

struct CustomDataSourceSpec {
  std::string name;
  std::string base_data_source;
  std::vector<RewriteRule> rewrites;
};

struct AnalysisOptions {
  std::vector<std::string> filenames;
  std::vector<std::string> base_filenames;
  std::vector<std::string> data_sources;
  std::vector<std::string> debug_filenames;
  std::vector<std::string> source_maps;
  std::vector<std::string> dsym_paths;
  std::vector<CustomDataSourceSpec> custom_data_sources;
  DemangleMode demangle = DemangleMode::kShort;
  std::optional<std::string> disassemble_function;
  bool dump_raw_map = false;
  TraceOptions trace;
  RollupOptions rollup;
};

enum class OutputFormat {
  kPrettyPrint,
  kCSV,
  kTSV,
};

enum class ShowDomain {
  kShowFile,
  kShowVM,
  kShowBoth,
};

struct OutputOptions {
  OutputFormat output_format = OutputFormat::kPrettyPrint;
  size_t max_label_len = 80;
  ShowDomain show = ShowDomain::kShowBoth;
  bool showAllSizesCSV = false;
};

}  // namespace bloaty

#endif  // BLOATY_OPTIONS_H_
