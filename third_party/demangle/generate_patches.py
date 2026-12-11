#!/usr/bin/env python3
"""
Script to regenerate patches/*.patch comparing local vendored demangler
sources against pinned upstream commits in METADATA.

Usage: python3 generate_patches.py

The script will:
1. Parse METADATA to get the upstream repository URLs and commit SHAs
2. Fetch the original upstream files for all tracked entries
3. Diff each local file against upstream using deterministic labels
   (a/<relpath> vs b/<relpath>, no timestamps)
4. Write/update patches/*.patch and remove stale patches for unmodified files
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import List, Tuple

sys.dont_write_bytecode = True

from update_sources import (
    LLVM_FILES,
    MetadataParser,
    SWIFT_FILES,
    fetch_batch,
)


def diff_against_upstream(
    original_content: bytes, modified_file: Path, rel_path: str
) -> str:
    """Return a unified diff (p1 format, no timestamps), or '' if identical."""
    local_content = modified_file.read_bytes()
    if original_content == local_content:
        return ""

    with tempfile.NamedTemporaryFile(
        prefix=".orig_", dir=modified_file.parent, delete=False
    ) as tf:
        tf.write(original_content)
        temp_orig = Path(tf.name)

    try:
        result = subprocess.run(
            [
                "diff",
                "-u",
                "--label",
                f"a/{rel_path}",
                "--label",
                f"b/{rel_path}",
                str(temp_orig),
                str(modified_file),
            ],
            capture_output=True,
            text=True,
        )
        if result.returncode == 0:
            return ""
        if result.returncode == 1:
            return result.stdout
        raise RuntimeError(f"diff failed for {rel_path}: {result.stderr}")
    finally:
        if temp_orig.exists():
            temp_orig.unlink()


def process_repo(
    repo_label: str,
    repo_url: str,
    version: str,
    files: List[Tuple[str, str]],
    script_dir: Path,
    patch_dir: Path,
) -> List[str]:
    """Fetch upstream files for one repo and update patches for modified files."""
    print(f"=== Checking {repo_label} ({len(files)} files) ===")
    upstream_contents = fetch_batch(repo_url, version, files)
    active_patches: List[str] = []

    for _, dest_path in files:
        modified_file = script_dir / dest_path
        if not modified_file.exists():
            raise FileNotFoundError(f"Tracked local file missing: {dest_path}")

        patch_name = dest_path.replace("/", "_") + ".patch"
        patch_file = patch_dir / patch_name
        diff_text = diff_against_upstream(
            upstream_contents[dest_path], modified_file, dest_path
        )

        if diff_text:
            active_patches.append(patch_name)
            if patch_file.exists() and patch_file.read_text(encoding="utf-8") == diff_text:
                print(f"  Unchanged: {patch_name}")
            else:
                patch_file.write_text(diff_text, encoding="utf-8")
                print(f"  Generated: {patch_name}")
        elif patch_file.exists():
            patch_file.unlink()
            print(f"  Removed obsolete patch: {patch_name}")

    print()
    return active_patches


def main() -> int:
    script_dir = Path(__file__).parent.resolve()
    os.chdir(script_dir)

    print("=== LLVM & Swift Demangler Patch Generator ===")
    print()

    metadata_path = script_dir / "METADATA"
    if not metadata_path.exists():
        print(f"Error: METADATA file not found at {metadata_path}", file=sys.stderr)
        return 1

    parser = MetadataParser(metadata_path)
    try:
        llvm_url, llvm_version = parser.get_repo_info("llvm-project")
        swift_url, swift_version = parser.get_repo_info("swift")
    except ValueError as e:
        print(f"Error parsing METADATA: {e}", file=sys.stderr)
        return 1

    print(f"LLVM repository:  {llvm_url}")
    print(f"LLVM version:     {llvm_version}")
    print(f"Swift repository: {swift_url}")
    print(f"Swift version:    {swift_version}")
    print()

    patch_dir = script_dir / "patches"
    patch_dir.mkdir(exist_ok=True)

    active_patches: List[str] = []
    active_patches.extend(
        process_repo("LLVM", llvm_url, llvm_version, LLVM_FILES, script_dir, patch_dir)
    )
    active_patches.extend(
        process_repo("Swift", swift_url, swift_version, SWIFT_FILES, script_dir, patch_dir)
    )

    # Remove any leftover patch files that don't correspond to any tracked file.
    active_set = set(active_patches)
    for existing in sorted(patch_dir.glob("*.patch")):
        if existing.name not in active_set:
            existing.unlink()
            print(f"Removed untracked patch: {existing.name}")

    print("=== Patch Generation Complete ===")
    if active_patches:
        print(f"Active patches ({len(active_patches)}):")
        for p in sorted(active_patches):
            print(f"  - {p}")
    else:
        print("No patches needed - all files match upstream")

    return 0


if __name__ == "__main__":
    sys.exit(main())
