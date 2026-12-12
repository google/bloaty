// Copyright 2017 Google Inc. All Rights Reserved.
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
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {

bool RunFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios_base::in | std::ios_base::binary);
  if (!in) {
    std::cerr << "Failed to open " << path.string() << std::endl;
    return false;
  }
  in.seekg(0, in.end);
  std::streamoff raw_length = in.tellg();
  if (raw_length < 0) {
    std::cerr << "Failed to read size of " << path.string() << std::endl;
    return false;
  }
  size_t length = static_cast<size_t>(raw_length);
  in.seekg(0, in.beg);
  std::cout << "Reading " << length << " bytes from " << path.string()
            << std::endl;
  // Allocate exactly length bytes so that we reliably catch buffer overflows.
  std::vector<char> bytes(length);
  if (length > 0 && !in.read(bytes.data(), bytes.size())) {
    std::cerr << "Failed to read " << path.string() << std::endl;
    return false;
  }
  LLVMFuzzerTestOneInput(reinterpret_cast<const uint8_t*>(bytes.data()),
                         bytes.size());
  std::cout << "Execution successful" << std::endl;
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::filesystem::path> inputs;
  for (int i = 1; i < argc; i++) {
    std::filesystem::path arg(argv[i]);
    if (std::filesystem::is_directory(arg)) {
      std::vector<std::filesystem::path> entries;
      for (const auto& entry : std::filesystem::directory_iterator(arg)) {
        if (entry.is_regular_file()) {
          entries.push_back(entry.path());
        }
      }
      std::sort(entries.begin(), entries.end());
      inputs.insert(inputs.end(), entries.begin(), entries.end());
    } else {
      inputs.push_back(std::move(arg));
    }
  }

  for (const auto& path : inputs) {
    if (!RunFile(path)) {
      return 1;
    }
  }
  return 0;
}
