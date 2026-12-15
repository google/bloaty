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

#ifndef BLOATY_CONFIG_PROTO_H_
#define BLOATY_CONFIG_PROTO_H_

#include <string_view>

#include "options.h"

namespace bloaty {

// Parses a textproto Options config file and merges it into |options|.
// Throws bloaty::Error if the file cannot be opened or fails to parse.
void MergeConfigFile(std::string_view path, AnalysisOptions* options);

// Parses textproto Options text and merges it into |options|.
// Leaves |options| unchanged and returns false if parsing fails.
bool MergeConfigText(std::string_view text, AnalysisOptions* options);

}  // namespace bloaty

#endif  // BLOATY_CONFIG_PROTO_H_
