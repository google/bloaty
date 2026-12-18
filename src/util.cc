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

#include "util.h"

using std::string_view;

namespace bloaty {

namespace internal {

std::string SubstituteImpl(std::string_view format,
                           std::span<const SubstituteArg> args) {
  size_t out_size = 0;
  for (size_t i = 0; i < format.size(); ++i) {
    if (format[i] != '$') {
      ++out_size;
      continue;
    }
    char next = format[++i];
    if (next == '$') {
      ++out_size;
    } else {
      out_size += args[static_cast<size_t>(next - '0')].piece().size();
    }
  }

  std::string out;
  out.reserve(out_size);
  for (size_t i = 0; i < format.size(); ++i) {
    if (format[i] != '$') {
      out.push_back(format[i]);
      continue;
    }
    char next = format[++i];
    if (next == '$') {
      out.push_back('$');
    } else {
      out.append(args[static_cast<size_t>(next - '0')].piece());
    }
  }
  return out;
}

}  // namespace internal

[[noreturn]] void Throw(const char* str, int line) {
  throw bloaty::Error(str, __FILE__, line);
}

std::string_view ReadUntilConsuming(std::string_view* data, char c) {
  std::string_view ret = ReadUntil(data, c);

  if (data->empty() || data->front() != c) {
    // Nothing left, meaning we didn't find the terminating character.
    if (c == '\0') {
      THROW("string is not NULL-terminated");
    }
    THROWF("could not find terminating character '$0'", c);
  }

  data->remove_prefix(1);  // Remove the terminating character also.
  return ret;
}

std::string_view ReadUntil(std::string_view* data, char c) {
  if (data->empty()) {
    return {};
  }
  const char* found =
      static_cast<const char*>(memchr(data->data(), c, data->size()));

  size_t len = (found == NULL) ? data->size() : (found - data->data());
  std::string_view val = data->substr(0, len);
  data->remove_prefix(len);
  return val;
}

void SkipWhitespace(std::string_view* data) {
  const char* c = data->data();
  const char* limit = c + data->size();
  while (c < limit) {
    if (*c == ' ' || *c == '\t' || *c == '\n' || *c == '\r') {
      c++;
    } else {
      break;
    }
  }
  data->remove_prefix(c - data->data());
}

std::string FixedWidthString(const std::string& input, size_t size) {
  if (input.size() < size) {
    std::string ret = input;
    while (ret.size() < size) {
      ret += " ";
    }
    return ret;
  } else {
    return input.substr(0, size);
  }
}

}  // namespace bloaty
