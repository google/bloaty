#!/usr/bin/env bash

# Makes a release tarball.  We include our dependencies/submodules,
# but we heavily prune their file lists to avoid including lots of
# extraneous baggage.  We also leave out Bloaty's tests, especially
# because some of the test data is large.

set -euo pipefail

if [ "$#" -ne 1 ]; then
  echo "Usage: make-release-tarball.sh VERSION" >&2
  exit 1
fi

VERSION="$1"
BASE="$PWD"
TMPDIR_ROOT="$(mktemp -d)"
trap 'rm -rf "$TMPDIR_ROOT"' EXIT
DIR="$TMPDIR_ROOT/bloaty-$VERSION"
mkdir -p "$DIR"

# Unfortunately tar on macOS doesn't support --transform, so copy files into a
# staging directory to add the versioned prefix.
{
  git ls-files --exclude-standard --recurse-submodules |
    grep -v '^third_party/googletest/' |
    grep -v '^tests/' |
    grep -v '^third_party/protobuf/' |
    grep -v '^third_party/capstone/\(suite\|bindings\|xcode\|msvc\|contrib\)/' |
    grep -v '^third_party/abseil-cpp/absl/time/internal/cctz/testdata/' |
    grep -v '^\.git'
  git ls-files --exclude-standard --recurse-submodules |
    grep -E '^third_party/protobuf/(CMakeLists\.txt|LICENSE|version\.json|src/|cmake/|upb/|upb_generator/|third_party/utf8_range/)'
} | rsync -R --files-from=- . "$DIR"

OUT="bloaty-$VERSION.tar.bz2"
tar -cjf "$BASE/$OUT" -C "$TMPDIR_ROOT" "bloaty-$VERSION"

echo "Created $OUT"

