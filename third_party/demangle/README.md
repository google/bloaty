# LLVM and Swift Demanglers

This directory contains minimal vendored subsets of the upstream LLVM
(`llvm/lib/Demangle`) and Swift (`lib/Demangling`) demangler libraries used by
Bloaty to demangle Itanium C++, Microsoft C++, Rust, and Swift symbols.

## Source Repositories

The upstream versions are pinned by full 40-character commit SHA in `METADATA`:

- **LLVM** (`https://github.com/llvm/llvm-project`, license: `LICENSE.llvm`):
  - `llvm/lib/Demangle/` (`ItaniumDemangle.cpp`, `MicrosoftDemangle.cpp`,
    `MicrosoftDemangleNodes.cpp`, `RustDemangle.cpp`)
  - `llvm/include/llvm/Demangle/`
  - Minimal header-only `llvm/ADT/` and `llvm/Support/` headers required by
    Swift's `lib/Demangling`
- **Swift** (`https://github.com/swiftlang/swift`, license: `LICENSE.swift`):
  - `swift/lib/Demangling/` (minimal linker-required subset; excludes
    unreferenced `OldRemangler.cpp`)
  - `swift/include/swift/` headers and `.def` files required by `lib/Demangling`

Minimal cross-platform configuration shims live separately under `config/`
(`config/llvm/Config/abi-breaking.h` and `config/llvm/Config/llvm-config.h`) so
that `llvm/` and `swift/` are managed exclusively by `update_sources.py`.

## Local Modifications

All local modifications to upstream files are tracked as unified patches in
`patches/` (applied with `patch -p1` relative to this directory):

- **`llvm_include_llvm_ADT_STLForwardCompat.h.patch`**: Adds `#include <iterator>`
  for `std::next` under Clang `-fmodules`.
- **`llvm_include_llvm_ADT_STLFunctionalExtras.h.patch`**: Adds `#include <cstddef>`
  for `std::nullptr_t` under Clang `-fmodules`.
- **`llvm_include_llvm_Support_Casting.h.patch`**: Adds `#include <cstddef>` and
  `#include <utility>` for `std::nullptr_t` and `std::move` under Clang `-fmodules`.
- **`llvm_include_llvm_Demangle_Utility.h.patch`**: Caps `OutputBuffer` at
  `kMaxCapacity` (4 MiB, matching Swift's `MaxIdentifierLength`) and frees the
  buffer before throwing `std::bad_alloc` on limit or `std::realloc` failure
  instead of calling `std::abort()`.
- **`swift_include_swift_Basic_Unreachable.h.patch`**: Defines
  `swift_unreachable` via `std::abort()` instead of including
  `swift/Runtime/Config.h`, avoiding Swift runtime headers and `-UNDEBUG`
  `llvm_unreachable_internal` link dependencies.
- **`swift_lib_Demangling_Punycode.cpp.patch`**: Uses `std::string_view::rfind`
  instead of `llvm::StringRef::find_last_of(char)` to avoid linking out-of-line
  `llvm::StringRef::rfind` from `libLLVMSupport`.
- **`swift_lib_Demangling_Demangler.cpp.patch`**:
  1. Guards `CharVector::append` against empty `StringRef` appends to avoid
     `memcpy(nullptr, ..., 0)` UBSan violations when `Elems == nullptr`.
  2. Guards `demangleIndex() + 1` in `demangleGenericParamIndex` and
     `demangleGenericSignature` against signed `int` overflow when
     `demangleIndex()` returns `INT_MAX`.
  3. Handles EOF (`case 0:`) inside `demangleFuncSpecParam` `case 'p':`
     without calling `pushBack()`, preventing an infinite-loop OOM when a
     truncated function specialization ends in `'p'`.
  4. Guards `RepeatCount + 27` in `demangleMultiSubstitutions` and `n + 1` in
     `demangleGenericSpecializationWithDroppedArguments` against signed `int`
     overflow when `demangleNatural()` returns near `INT_MAX`.
  5. Requires `Node::Kind::Identifier` for `AnonymousDescriptor` (`MXY`)
     discriminators in `demanglePrivateContextDescriptor` so non-text nodes
     cannot reach `Remangler::mangleIdentifierImpl`.
  6. Returns an empty `parentID` instead of asserting when `mangleNode` fails
     in `setParentForOpaqueReturnTypeNodes`, and verifies `FuncType` is a
     function type before popping `EmptyList` in `popFunctionParamLabels`.
- **`swift_lib_Demangling_NodePrinter.cpp.patch`**:
  1. Guards `optionalGenSig` in `AutoDiffSubsetParametersThunk` against
     `size_t` underflow when `currentIndex == 0`.
  2. Replaces `printer_unreachable` on stray `DependentGenericParamCount`,
     `DependentGenericParamPackMarker`, and `DependentGenericParamValueMarker`
     nodes with `setInvalid(); return nullptr;` so malformed symbols do not
     abort, and replaces the `assert(false)` default in `printFunctionType`
     with `setInvalid(); return;`.
  3. Handles 3-child `*AttachedMacroExpansion` nodes (when
     `demangleMacroExpansion` omits `attachedName`), guards child count and
     discriminator `hasIndex()`, and guards `(int)getIndex() + 1` against
     signed `int` overflow when `getIndex() >= INT_MAX` across macro expansion
     and closure cases.
- **`swift_lib_Demangling_Remangler.cpp.patch`**:
  1. Guards `mangleIdentifierImpl` against null or non-text nodes with
     `ManglingError::InvalidIdentifier`.

## Reproducibility

### Updating Sources

1. Edit `METADATA` to update the pinned 40-character commit SHA(s) and
   `last_upgrade_date`.
2. Preview changes without modifying files:
   ```bash
   python3 third_party/demangle/update_sources.py --dry-run
   ```
3. Fetch pinned upstream files directly from GitHub and apply `patches/`:
   ```bash
   python3 third_party/demangle/update_sources.py
   ```

No local LLVM or Swift checkout or build directory is required.

### Regenerating Patches

If you edit vendored files under `llvm/` or `swift/`:

```bash
python3 third_party/demangle/generate_patches.py
```

This compares every tracked file against the pinned upstream commit in
`METADATA`, updates `patches/*.patch` deterministically without timestamps, and
removes any obsolete patch files.
