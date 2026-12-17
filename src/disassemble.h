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

#ifndef BLOATY_DISASSEMBLE_H_
#define BLOATY_DISASSEMBLE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "bloaty.h"
#include "capstone/capstone.h"

namespace bloaty {

class CapstoneHandle {
 public:
  CapstoneHandle(cs_arch arch, cs_mode mode) {
    if (cs_open(arch, mode, &handle_) != CS_ERR_OK) {
      THROW("Couldn't initialize Capstone");
    }
    if (cs_option(handle_, CS_OPT_DETAIL, CS_OPT_ON) != CS_ERR_OK) {
      cs_close(&handle_);
      THROW("Couldn't initialize Capstone");
    }
  }
  CapstoneHandle(const CapstoneHandle&) = delete;
  CapstoneHandle& operator=(const CapstoneHandle&) = delete;
  ~CapstoneHandle() { cs_close(&handle_); }

  csh get() const { return handle_; }

 private:
  csh handle_ = 0;
};

class CapstoneInsn {
 public:
  CapstoneInsn(cs_insn* insn, size_t count) : insn_(insn), count_(count) {}
  CapstoneInsn(const CapstoneInsn&) = delete;
  CapstoneInsn& operator=(const CapstoneInsn&) = delete;
  ~CapstoneInsn() {
    if (insn_ != nullptr) {
      cs_free(insn_, count_);
    }
  }

  cs_insn* get() const { return insn_; }

 private:
  cs_insn* insn_ = nullptr;
  size_t count_ = 0;
};

struct DisassemblyInfo {
  std::string_view text;
  DualMap symbol_map;
  cs_arch arch;
  cs_mode mode;
  uint64_t start_address;
};

class ReferenceDisassembler {
 public:
  ReferenceDisassembler(cs_arch arch, cs_mode mode);
  ReferenceDisassembler(const ReferenceDisassembler&) = delete;
  ReferenceDisassembler& operator=(const ReferenceDisassembler&) = delete;

  void FindReferences(std::string_view text, uint64_t start_address,
                      RangeSink* sink);

 private:
  CapstoneHandle handle_;
  CapstoneInsn insn_;
};

std::string DisassembleFunction(const DisassemblyInfo& info);
bool CanDisassembleFindReferences(cs_arch arch, cs_mode mode);

}  // namespace bloaty

#endif  // BLOATY_DISASSEMBLE_H_
