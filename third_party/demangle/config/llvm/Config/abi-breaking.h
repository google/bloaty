// Minimal standalone shim for llvm/Config/abi-breaking.h.
// Bloaty vendors only header-only LLVM ADT/Support helpers for Swift
// demangling and does not link libLLVMSupport.

#ifndef LLVM_ABI_BREAKING_CHECKS_H
#define LLVM_ABI_BREAKING_CHECKS_H

#define LLVM_ENABLE_ABI_BREAKING_CHECKS 0
#define LLVM_ENABLE_REVERSE_ITERATION 0

#endif  // LLVM_ABI_BREAKING_CHECKS_H
