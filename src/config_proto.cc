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

#include "config_proto.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#include "bloaty.pb.h"
#include "google/protobuf/io/zero_copy_stream_impl.h"
#include "google/protobuf/text_format.h"
#include "util.h"

namespace bloaty {
namespace {

void ApplyProtoOptions(const Options& proto, AnalysisOptions* out) {
  for (const auto& filename : proto.filename()) {
    out->filenames.push_back(filename);
  }
  for (const auto& base_filename : proto.base_filename()) {
    out->base_filenames.push_back(base_filename);
  }
  for (const auto& debug_filename : proto.debug_filename()) {
    out->debug_filenames.push_back(debug_filename);
  }
  for (const auto& source_map : proto.source_map()) {
    out->source_maps.push_back(source_map);
  }
  for (const auto& dsym_path : proto.dsym_path()) {
    out->dsym_paths.push_back(dsym_path);
  }
  for (const auto& data_source : proto.data_source()) {
    out->data_sources.push_back(data_source);
  }
  for (const auto& custom : proto.custom_data_source()) {
    CustomDataSourceSpec spec;
    spec.name = custom.name();
    spec.base_data_source = custom.base_data_source();
    spec.rewrites.reserve(static_cast<size_t>(custom.rewrite_size()));
    for (const auto& rewrite : custom.rewrite()) {
      spec.rewrites.push_back({rewrite.pattern(), rewrite.replacement()});
    }
    out->custom_data_sources.push_back(std::move(spec));
  }

  if (proto.has_max_rows_per_level()) {
    // max_rows_per_level: 0 means "show all rows" (same as -n 0).
    out->rollup.max_rows_per_level = proto.max_rows_per_level() == 0
                                         ? std::numeric_limits<int64_t>::max()
                                         : proto.max_rows_per_level();
  }
  if (proto.has_demangle()) {
    switch (proto.demangle()) {
      case Options::DEMANGLE_SHORT:
        out->demangle = DemangleMode::kShort;
        break;
      case Options::DEMANGLE_FULL:
        out->demangle = DemangleMode::kFull;
        break;
      case Options::DEMANGLE_NONE:
        out->demangle = DemangleMode::kNone;
        break;
      default:
        BLOATY_UNREACHABLE();
    }
  }
  if (proto.has_sort_by()) {
    switch (proto.sort_by()) {
      case Options::SORTBY_BOTH:
        out->rollup.sort_by = SortBy::kBoth;
        break;
      case Options::SORTBY_VMSIZE:
        out->rollup.sort_by = SortBy::kVMSize;
        break;
      case Options::SORTBY_FILESIZE:
        out->rollup.sort_by = SortBy::kFileSize;
        break;
      default:
        BLOATY_UNREACHABLE();
    }
  }
  if (proto.has_verbose_level()) {
    out->trace.verbose_level = proto.verbose_level();
  }
  if (proto.has_debug_vmaddr()) {
    out->trace.debug_vmaddr = proto.debug_vmaddr();
  }
  if (proto.has_debug_fileoff()) {
    out->trace.debug_fileoff = proto.debug_fileoff();
  }
  if (proto.has_disassemble_function()) {
    out->disassemble_function = proto.disassemble_function();
  }
  if (proto.has_source_filter()) {
    out->rollup.source_filter = proto.source_filter();
  }
  if (proto.has_dump_raw_map()) {
    out->dump_raw_map = proto.dump_raw_map();
  }
}

}  // namespace

void MergeConfigFile(std::string_view path, AnalysisOptions* options) {
  std::ifstream input_file(std::string(path), std::ios::in);
  if (!input_file.is_open()) {
    THROWF("couldn't open file $0", path);
  }
  Options tmp;
  google::protobuf::io::IstreamInputStream stream(&input_file);
  if (!google::protobuf::TextFormat::Merge(&stream, &tmp)) {
    THROWF("error parsing configuration out of file $0", path);
  }
  ApplyProtoOptions(tmp, options);
}

bool MergeConfigText(std::string_view text, AnalysisOptions* options) {
  Options tmp;
  if (!google::protobuf::TextFormat::MergeFromString(std::string(text), &tmp)) {
    return false;
  }
  ApplyProtoOptions(tmp, options);
  return true;
}

}  // namespace bloaty
