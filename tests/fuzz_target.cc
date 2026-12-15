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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

#include "bloaty.h"

namespace {

// Sources scanned when supported; kSegments is the fallback below.
constexpr bloaty::DataSource kSources[] = {
    bloaty::DataSource::kSections,       bloaty::DataSource::kShortSymbols,
    bloaty::DataSource::kCompileUnits,   bloaty::DataSource::kInlines,
    bloaty::DataSource::kArchiveMembers,
};

bool TryScan(const bloaty::ObjectFile& file, bloaty::DataSource source) {
  try {
    bloaty::RollupOutput output;
    bloaty::ScanObjectFile(file, std::span(&source, 1), &output);
    return true;
  } catch (const bloaty::Error&) {
    return false;
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  std::unique_ptr<bloaty::InputFile> input =
      std::make_unique<bloaty::MemoryInputFile>(
          std::string_view(reinterpret_cast<const char*>(data), size),
          "fuzz_input");

  std::unique_ptr<bloaty::ObjectFile> file;
  try {
    file = bloaty::TryOpenObjectFile(input);
    if (!file) return 0;
  } catch (const bloaty::Error&) {
    return 0;
  }

  // Fuzz ELF NoteIter, Mach-O LC_UUID, and Wasm sourceMappingURL without
  // letting malformed metadata block the scans below.
  try {
    (void)file->GetBuildId();
  } catch (const bloaty::Error&) {
  }

  bool scanned = false;
  for (bloaty::DataSource source : kSources) {
    if (!file->SupportsDataSource(source)) continue;
    scanned |= TryScan(*file, source);
  }
  if (!scanned) {
    // kSegments already ran as each scan's base map; only retry it when every
    // scan above threw (e.g., ELF with corrupt section headers).
    TryScan(*file, bloaty::DataSource::kSegments);
  }
  return 0;
}
