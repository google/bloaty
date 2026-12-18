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

#include "disassemble.h"

#include <string>
#include <string_view>

#include "absl/strings/str_cat.h"
#include "bloaty.h"
#include "capstone/capstone.h"
#include "re.h"
#include "util.h"

using std::string_view;

namespace bloaty {

namespace {

static std::string RightPad(const std::string& input, size_t size) {
  std::string ret = input;
  while (ret.size() < size) {
    ret += " ";
  }
  return ret;
}

cs_arch CheckedReferenceArch(cs_arch arch, cs_mode mode) {
  if (!CanDisassembleFindReferences(arch, mode)) {
    THROW("Unsupported architecture for reference disassembly");
  }
  return arch;
}

cs_insn* AllocCapstoneInsn(csh handle) {
  cs_insn* insn = cs_malloc(handle);
  if (insn == nullptr) {
    THROW("Couldn't allocate Capstone instruction.");
  }
  return insn;
}

}  // anonymous namespace

bool CanDisassembleFindReferences(cs_arch arch, cs_mode mode) {
  // Only RIP-relative addressing is inspected; 32-bit x86 has no EIP-relative
  // addressing mode.
  return arch == CS_ARCH_X86 && mode == CS_MODE_64;
}

ReferenceDisassembler::ReferenceDisassembler(cs_arch arch, cs_mode mode)
    : handle_(CheckedReferenceArch(arch, mode), mode),
      insn_(AllocCapstoneInsn(handle_.get()), 1) {}

void ReferenceDisassembler::FindReferences(string_view text,
                                           uint64_t start_address,
                                           RangeSink* sink) {
  if (text.empty()) {
    THROW("Tried to disassemble empty function.");
  }

  cs_insn* in = insn_.get();
  uint64_t address = start_address;
  const uint8_t* ptr = reinterpret_cast<const uint8_t*>(text.data());
  size_t size = text.size();

  while (size > 0) {
    if (!cs_disasm_iter(handle_.get(), &ptr, &size, &address, in)) {
      // Some symbols that end up in the .text section aren't really functions
      // but data.  Not sure why this happens.
      if (verbose_level > 1) {
        printf("Error disassembling function at address: %" PRIx64 "\n",
               address);
      }
      return;
    }

    size_t count = in->detail->x86.op_count;
    for (size_t i = 0; i < count; i++) {
      cs_x86_op* op = &in->detail->x86.operands[i];
      if (op->type == X86_OP_MEM && op->mem.base == X86_REG_RIP &&
          op->mem.segment == X86_REG_INVALID &&
          op->mem.index == X86_REG_INVALID) {
        uint64_t to_address = in->address + in->size + op->mem.disp;
        if (to_address) {
          sink->AddVMRangeForVMAddr("x86_disassemble", in->address, to_address,
                                    RangeSink::kUnknownSize);
        }
      }
    }
  }
}

bool TryGetJumpTarget(cs_arch arch, cs_insn* in, uint64_t* target) {
  switch (arch) {
    case CS_ARCH_X86:
      switch (in->id) {
        case X86_INS_JAE:
        case X86_INS_JA:
        case X86_INS_JBE:
        case X86_INS_JB:
        case X86_INS_JCXZ:
        case X86_INS_JECXZ:
        case X86_INS_JE:
        case X86_INS_JGE:
        case X86_INS_JG:
        case X86_INS_JLE:
        case X86_INS_JL:
        case X86_INS_JMP:
        case X86_INS_JNE:
        case X86_INS_JNO:
        case X86_INS_JNP:
        case X86_INS_JNS:
        case X86_INS_JO:
        case X86_INS_JP:
        case X86_INS_JS:
        case X86_INS_CALL: {
          if (in->detail == nullptr || in->detail->x86.op_count == 0) {
            return false;
          }
          auto op0 = in->detail->x86.operands[0];
          if (op0.type == X86_OP_IMM) {
            *target = op0.imm;
            return true;
          }
          return false;
        }
        default:
          return false;
      }
    default:
      return false;
  }
}

std::string DisassembleFunction(const DisassemblyInfo& info) {
  std::string ret;

  CapstoneHandle handle(info.arch, info.mode);

  if (info.text.size() == 0) {
    THROW("Tried to disassemble empty function.");
  }

  cs_insn* insn = nullptr;
  size_t count = cs_disasm(handle.get(),
                           reinterpret_cast<const uint8_t*>(info.text.data()),
                           info.text.size(), info.start_address, 0, &insn);
  CapstoneInsn insn_guard(insn, count);

  if (count == 0) {
    THROW("Error disassembling function.");
  }

  std::map<uint64_t, int> local_labels;

  for (size_t i = 0; i < count; i++) {
    cs_insn* in = insn + i;
    uint64_t target;
    if (TryGetJumpTarget(info.arch, in, &target) &&
        target >= info.start_address &&
        (target - info.start_address) < info.text.size()) {
      local_labels[target] = 0;  // Fill in real value later.
    }
  }

  int label = 0;
  for (auto& pair : local_labels) {
    pair.second = label++;
  }

  for (size_t i = 0; i < count; i++) {
    cs_insn* in = insn + i;
    string_view mnemonic(in->mnemonic);
    std::string op_str(in->op_str);
    std::string match;
    std::string label;

    if (info.arch == CS_ARCH_X86) {
      if (in->id == X86_INS_LEA) {
        ReImpl::GlobalReplace(&op_str, "\\w?word ptr ", "");
      } else if (in->id == X86_INS_NOP) {
        op_str.clear();
      } else {
        // qword ptr => QWORD
        while (ReImpl::PartialMatch(op_str, "(\\w?word) ptr", &match)) {
          std::string upper_match = match;
          for (char& c : upper_match) {
            if (c >= 'a' && c <= 'z') {
              c = static_cast<char>(c - ('a' - 'A'));
            }
          }
          ReImpl::Replace(&op_str, match + " ptr", upper_match);
        }
      }
    }

    ReImpl::GlobalReplace(&op_str, " ", "");

    auto iter = local_labels.find(in->address);
    if (iter != local_labels.end()) {
      label = std::to_string(iter->second) + ":";
    }

    uint64_t target;
    if (TryGetJumpTarget(info.arch, in, &target)) {
      auto iter = local_labels.find(target);
      std::string label;
      if (iter != local_labels.end()) {
        if (target > in->address) {
          op_str = ">" + std::to_string(iter->second);
        } else {
          op_str = "<" + std::to_string(iter->second);
        }
      } else if (info.symbol_map.vm_map.TryGetLabel(target, &label)) {
        op_str = label;
      }
    }

    absl::StrAppend(&ret, " ", RightPad(label, 4),
                    RightPad(std::string(mnemonic), 8), " ", op_str, "\n");
  }

  return ret;
}

}  // namespace bloaty
