#!/usr/bin/env python3
"""
Script to update vendored LLVM and Swift demangler sources from upstream.

Fetches pinned commits directly from raw.githubusercontent.com (no local
LLVM or Swift clone or build directory required) and applies local patches
from patches/.

Usage: python3 update_sources.py [--dry-run]

The script will:
1. Parse METADATA to get the upstream git repository URLs and commit hashes
2. Fetch the pinned source, header, and license files from GitHub
3. Replace llvm/, swift/, LICENSE.llvm, and LICENSE.swift atomically
4. Apply local modifications from patches/*.patch
"""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from typing import Dict, List, Tuple
import urllib.error
import urllib.request


# Format: (source_path_in_repo, destination_path_relative_to_script_dir)
LLVM_FILES: List[Tuple[str, str]] = [
    ("llvm/LICENSE.TXT", "LICENSE.llvm"),
    # LLVM Demangle headers and implementation (Itanium, Microsoft, Rust).
    ("llvm/include/llvm/Demangle/Demangle.h", "llvm/include/llvm/Demangle/Demangle.h"),
    ("llvm/include/llvm/Demangle/DemangleConfig.h", "llvm/include/llvm/Demangle/DemangleConfig.h"),
    ("llvm/include/llvm/Demangle/ItaniumDemangle.h", "llvm/include/llvm/Demangle/ItaniumDemangle.h"),
    ("llvm/include/llvm/Demangle/ItaniumNodes.def", "llvm/include/llvm/Demangle/ItaniumNodes.def"),
    ("llvm/include/llvm/Demangle/MicrosoftDemangle.h", "llvm/include/llvm/Demangle/MicrosoftDemangle.h"),
    ("llvm/include/llvm/Demangle/MicrosoftDemangleNodes.h", "llvm/include/llvm/Demangle/MicrosoftDemangleNodes.h"),
    ("llvm/include/llvm/Demangle/StringViewExtras.h", "llvm/include/llvm/Demangle/StringViewExtras.h"),
    ("llvm/include/llvm/Demangle/Utility.h", "llvm/include/llvm/Demangle/Utility.h"),
    ("llvm/lib/Demangle/ItaniumDemangle.cpp", "llvm/lib/Demangle/ItaniumDemangle.cpp"),
    ("llvm/lib/Demangle/MicrosoftDemangle.cpp", "llvm/lib/Demangle/MicrosoftDemangle.cpp"),
    ("llvm/lib/Demangle/MicrosoftDemangleNodes.cpp", "llvm/lib/Demangle/MicrosoftDemangleNodes.cpp"),
    ("llvm/lib/Demangle/RustDemangle.cpp", "llvm/lib/Demangle/RustDemangle.cpp"),
    # Minimal LLVM ADT/Support headers required by Swift's lib/Demangling.
    ("llvm/include/llvm-c/DataTypes.h", "llvm/include/llvm-c/DataTypes.h"),
    ("llvm/include/llvm/ADT/ADL.h", "llvm/include/llvm/ADT/ADL.h"),
    ("llvm/include/llvm/ADT/DenseMapInfo.h", "llvm/include/llvm/ADT/DenseMapInfo.h"),
    ("llvm/include/llvm/ADT/PointerIntPair.h", "llvm/include/llvm/ADT/PointerIntPair.h"),
    ("llvm/include/llvm/ADT/STLExtras.h", "llvm/include/llvm/ADT/STLExtras.h"),
    ("llvm/include/llvm/ADT/STLForwardCompat.h", "llvm/include/llvm/ADT/STLForwardCompat.h"),
    ("llvm/include/llvm/ADT/STLFunctionalExtras.h", "llvm/include/llvm/ADT/STLFunctionalExtras.h"),
    ("llvm/include/llvm/ADT/StringRef.h", "llvm/include/llvm/ADT/StringRef.h"),
    ("llvm/include/llvm/ADT/StringSwitch.h", "llvm/include/llvm/ADT/StringSwitch.h"),
    ("llvm/include/llvm/ADT/bit.h", "llvm/include/llvm/ADT/bit.h"),
    ("llvm/include/llvm/ADT/iterator.h", "llvm/include/llvm/ADT/iterator.h"),
    ("llvm/include/llvm/ADT/iterator_range.h", "llvm/include/llvm/ADT/iterator_range.h"),
    ("llvm/include/llvm/Support/Alignment.h", "llvm/include/llvm/Support/Alignment.h"),
    ("llvm/include/llvm/Support/Casting.h", "llvm/include/llvm/Support/Casting.h"),
    ("llvm/include/llvm/Support/Compiler.h", "llvm/include/llvm/Support/Compiler.h"),
    ("llvm/include/llvm/Support/DataTypes.h", "llvm/include/llvm/Support/DataTypes.h"),
    ("llvm/include/llvm/Support/ErrorHandling.h", "llvm/include/llvm/Support/ErrorHandling.h"),
    ("llvm/include/llvm/Support/MathExtras.h", "llvm/include/llvm/Support/MathExtras.h"),
    ("llvm/include/llvm/Support/PointerLikeTypeTraits.h", "llvm/include/llvm/Support/PointerLikeTypeTraits.h"),
    ("llvm/include/llvm/Support/type_traits.h", "llvm/include/llvm/Support/type_traits.h"),
    ("llvm/include/llvm/Support/xxhash.h", "llvm/include/llvm/Support/xxhash.h"),
]

SWIFT_FILES: List[Tuple[str, str]] = [
    ("LICENSE.txt", "LICENSE.swift"),
    # Swift Demangling headers and definitions.
    ("include/swift/ABI/InvertibleProtocols.def", "swift/include/swift/ABI/InvertibleProtocols.def"),
    ("include/swift/AST/Ownership.h", "swift/include/swift/AST/Ownership.h"),
    ("include/swift/AST/ReferenceStorage.def", "swift/include/swift/AST/ReferenceStorage.def"),
    ("include/swift/Basic/InlineBitfield.h", "swift/include/swift/Basic/InlineBitfield.h"),
    ("include/swift/Basic/LLVM.h", "swift/include/swift/Basic/LLVM.h"),
    ("include/swift/Basic/MacroRoles.def", "swift/include/swift/Basic/MacroRoles.def"),
    ("include/swift/Basic/STLExtras.h", "swift/include/swift/Basic/STLExtras.h"),
    ("include/swift/Basic/Unreachable.h", "swift/include/swift/Basic/Unreachable.h"),
    ("include/swift/Demangling/Demangle.h", "swift/include/swift/Demangling/Demangle.h"),
    ("include/swift/Demangling/DemangleNodes.def", "swift/include/swift/Demangling/DemangleNodes.def"),
    ("include/swift/Demangling/Demangler.h", "swift/include/swift/Demangling/Demangler.h"),
    ("include/swift/Demangling/Errors.h", "swift/include/swift/Demangling/Errors.h"),
    ("include/swift/Demangling/ManglingFlavor.h", "swift/include/swift/Demangling/ManglingFlavor.h"),
    ("include/swift/Demangling/ManglingMacros.h", "swift/include/swift/Demangling/ManglingMacros.h"),
    ("include/swift/Demangling/ManglingUtils.h", "swift/include/swift/Demangling/ManglingUtils.h"),
    ("include/swift/Demangling/NamespaceMacros.h", "swift/include/swift/Demangling/NamespaceMacros.h"),
    ("include/swift/Demangling/Punycode.h", "swift/include/swift/Demangling/Punycode.h"),
    ("include/swift/Demangling/StandardTypesMangling.def", "swift/include/swift/Demangling/StandardTypesMangling.def"),
    ("include/swift/Demangling/ValueWitnessMangling.def", "swift/include/swift/Demangling/ValueWitnessMangling.def"),
    ("include/swift/Strings.h", "swift/include/swift/Strings.h"),
    # Swift Demangling implementation.
    ("lib/Demangling/Context.cpp", "swift/lib/Demangling/Context.cpp"),
    ("lib/Demangling/Demangler.cpp", "swift/lib/Demangling/Demangler.cpp"),
    ("lib/Demangling/DemanglerAssert.h", "swift/lib/Demangling/DemanglerAssert.h"),
    ("lib/Demangling/DemanglingErrorHandling.cpp", "swift/lib/Demangling/DemanglingErrorHandling.cpp"),
    ("lib/Demangling/ManglingUtils.cpp", "swift/lib/Demangling/ManglingUtils.cpp"),
    ("lib/Demangling/NodeDumper.cpp", "swift/lib/Demangling/NodeDumper.cpp"),
    ("lib/Demangling/NodePrinter.cpp", "swift/lib/Demangling/NodePrinter.cpp"),
    ("lib/Demangling/OldDemangler.cpp", "swift/lib/Demangling/OldDemangler.cpp"),
    ("lib/Demangling/Ownership.cpp", "swift/lib/Demangling/Ownership.cpp"),
    ("lib/Demangling/Punycode.cpp", "swift/lib/Demangling/Punycode.cpp"),
    ("lib/Demangling/Remangler.cpp", "swift/lib/Demangling/Remangler.cpp"),
    ("lib/Demangling/RemanglerBase.h", "swift/lib/Demangling/RemanglerBase.h"),
]


class MetadataParser:
    """Parser for the METADATA file format."""

    def __init__(self, metadata_path: Path):
        self.metadata_path = metadata_path
        with open(metadata_path, "r", encoding="utf-8") as f:
            self.content = f.read()

    def parse_third_party_blocks(self) -> List[Dict[str, str]]:
        """Parse all third_party blocks from METADATA."""
        blocks = []
        current_block = None
        in_third_party = False
        brace_depth = 0

        for line in self.content.split("\n"):
            line = line.strip()

            if line == "third_party {":
                in_third_party = True
                brace_depth = 1
                current_block = {}
            elif line.endswith("{") and in_third_party:
                brace_depth += 1
            elif line == "}" and in_third_party:
                brace_depth -= 1
                if brace_depth == 0:
                    in_third_party = False
                    if current_block:
                        blocks.append(current_block)
                        current_block = None
            elif in_third_party and current_block is not None:
                match = re.match(r'(\w+):\s*"([^"]+)"', line)
                if match:
                    key, value = match.groups()
                    current_block[key] = value
                else:
                    match = re.match(r"(\w+):\s*(\S+)", line)
                    if match:
                        key, value = match.groups()
                        current_block[key] = value

        return blocks

    def get_repo_info(self, repo_name: str) -> Tuple[str, str]:
        """Get (url, version) for a repository whose URL contains repo_name."""
        for block in self.parse_third_party_blocks():
            url = block.get("value", "")
            if repo_name in url:
                version = block.get("version", "")
                if not re.fullmatch(r"[0-9a-f]{40}", version):
                    raise ValueError(
                        f"Expected 40-char commit SHA for {repo_name}, got: {version!r}"
                    )
                return url, version

        raise ValueError(f"Could not find {repo_name} repository in METADATA")


def build_raw_github_url(repo_url: str, commit: str, source_path: str) -> str:
    """Convert a github.com repository URL + commit + path to raw.githubusercontent.com."""
    if "github.com/" not in repo_url:
        raise ValueError(f"Unsupported repository URL: {repo_url}")
    repo_path = repo_url.split("github.com/", 1)[1].removesuffix(".git").strip("/")
    return f"https://raw.githubusercontent.com/{repo_path}/{commit}/{source_path}"


def fetch_file_from_github(repo_url: str, commit: str, source_path: str) -> bytes:
    """Fetch a single file from GitHub at a pinned commit."""
    raw_url = build_raw_github_url(repo_url, commit, source_path)
    req = urllib.request.Request(raw_url, headers={"User-Agent": "bloaty-demangle-updater"})
    try:
        with urllib.request.urlopen(req, timeout=30) as response:
            return response.read()
    except urllib.error.HTTPError as e:
        raise RuntimeError(f"Failed to download {raw_url}: {e}") from e
    except urllib.error.URLError as e:
        raise RuntimeError(f"Network error downloading {raw_url}: {e}") from e
    except Exception as e:
        raise RuntimeError(
            f"Unexpected error downloading {raw_url}: {type(e).__name__}: {e}"
        ) from e


def fetch_batch(
    repo_url: str,
    commit: str,
    files: List[Tuple[str, str]],
    max_workers: int = 12,
) -> Dict[str, bytes]:
    """Download a batch of files concurrently, returning {dest_path: content}."""
    results: Dict[str, bytes] = {}
    with ThreadPoolExecutor(max_workers=max_workers) as executor:
        future_to_pair = {
            executor.submit(fetch_file_from_github, repo_url, commit, src): (src, dst)
            for src, dst in files
        }
        for future in as_completed(future_to_pair):
            src, dst = future_to_pair[future]
            results[dst] = future.result()
    return results


def apply_patches(target_dir: Path, patch_dir: Path, dry_run: bool) -> None:
    """Apply all patches/*.patch in sorted order with patch -p1."""
    if not patch_dir.exists():
        print("  No patches directory found")
        return

    patch_files = sorted(patch_dir.glob("*.patch"))
    if not patch_files:
        print("  No patch files found")
        return

    for patch_file in patch_files:
        print(f"  Applying: {patch_file.name}")
        if dry_run:
            continue
        result = subprocess.run(
            [
                "patch",
                "-p1",
                "-f",
                "--no-backup-if-mismatch",
                "-i",
                str(patch_file.resolve()),
            ],
            cwd=target_dir,
            capture_output=True,
            text=True,
            input="",
        )
        if result.returncode != 0:
            if result.stdout:
                print(f"    stdout:\n{result.stdout}")
            if result.stderr:
                print(f"    stderr:\n{result.stderr}")
            raise RuntimeError(
                f"Patch {patch_file.name} failed with exit code {result.returncode}"
            )
        print("    Success")


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Update vendored LLVM and Swift demangler sources from upstream"
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help="Show what would be downloaded and patched without modifying files",
    )
    args = parser.parse_args()

    script_dir = Path(__file__).parent.resolve()
    os.chdir(script_dir)

    print("=== LLVM & Swift Demangler Update Script ===")
    print()

    if args.dry_run:
        print("Dry run mode - No files will be modified")
        print()

    metadata_path = script_dir / "METADATA"
    if not metadata_path.exists():
        print(f"Error: METADATA file not found at {metadata_path}", file=sys.stderr)
        return 1

    metadata_parser = MetadataParser(metadata_path)
    try:
        llvm_url, llvm_version = metadata_parser.get_repo_info("llvm-project")
        swift_url, swift_version = metadata_parser.get_repo_info("swift")
    except ValueError as e:
        print(f"Error parsing METADATA: {e}", file=sys.stderr)
        return 1

    print(f"LLVM repository:  {llvm_url}")
    print(f"LLVM version:     {llvm_version}")
    print(f"Swift repository: {swift_url}")
    print(f"Swift version:    {swift_version}")
    print()

    if args.dry_run:
        print(f"=== Would fetch {len(LLVM_FILES)} LLVM files ===")
        for src, dst in LLVM_FILES:
            print(f"  {src} -> {dst}")
        print()
        print(f"=== Would fetch {len(SWIFT_FILES)} Swift files ===")
        for src, dst in SWIFT_FILES:
            print(f"  {src} -> {dst}")
        print()
        print("=== Would apply local patches ===")
        apply_patches(script_dir, script_dir / "patches", dry_run=True)
        print()
        print("=== Dry run complete ===")
        return 0

    print(f"=== Fetching {len(LLVM_FILES)} LLVM files ===")
    llvm_contents = fetch_batch(llvm_url, llvm_version, LLVM_FILES)
    print(f"  Downloaded {len(llvm_contents)} files")
    print()

    print(f"=== Fetching {len(SWIFT_FILES)} Swift files ===")
    swift_contents = fetch_batch(swift_url, swift_version, SWIFT_FILES)
    print(f"  Downloaded {len(swift_contents)} files")
    print()

    # Stage everything in a temporary directory and apply patches before
    # replacing the live tree so a failed download or patch never leaves a
    # half-updated checkout.
    with tempfile.TemporaryDirectory(prefix=".update_stage_", dir=script_dir) as tmp:
        stage_dir = Path(tmp)
        for dest_path, content in {**llvm_contents, **swift_contents}.items():
            out_file = stage_dir / dest_path
            out_file.parent.mkdir(parents=True, exist_ok=True)
            out_file.write_bytes(content)

        print("=== Applying local patches ===")
        apply_patches(stage_dir, script_dir / "patches", dry_run=False)
        print()

        # Replace managed outputs atomically-ish (directory swap per subtree).
        for subdir in ("llvm", "swift"):
            dst_dir = script_dir / subdir
            src_dir = stage_dir / subdir
            if dst_dir.exists():
                shutil.rmtree(dst_dir)
            shutil.move(str(src_dir), str(dst_dir))

        for license_name in ("LICENSE.llvm", "LICENSE.swift"):
            shutil.move(str(stage_dir / license_name), str(script_dir / license_name))

    print("=== Update complete ===")
    print()
    print("Next steps:")
    print("1. Review changes: git diff")
    print("2. If local modifications changed, run: python3 generate_patches.py")
    print("3. Update METADATA last_upgrade_date if bumping pinned commits")
    print("4. Build and run full test + sanitizer + repro suite")
    return 0


if __name__ == "__main__":
    sys.exit(main())
