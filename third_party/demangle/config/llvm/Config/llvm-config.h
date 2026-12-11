// Minimal cross-platform shim for llvm/Config/llvm-config.h.
// Bloaty builds the vendored LLVM and Swift demanglers statically without
// linking libLLVMSupport.

#ifndef LLVM_CONFIG_H
#define LLVM_CONFIG_H

#define LLVM_ENABLE_THREADS 1
#define LLVM_HAS_ATOMICS 1
#define LLVM_UNREACHABLE_OPTIMIZE 0

#if !defined(_WIN32)
#define LLVM_ON_UNIX 1
#endif

#endif  // LLVM_CONFIG_H
