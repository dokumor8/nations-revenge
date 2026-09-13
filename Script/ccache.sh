#!/usr/bin/env bash
#
# ccache launcher.
#
# It exists because ccache's default cache lives under $HOME, which is not necessarily writable —
# in a sandboxed build that turns every compilation into "ccache: error: Read-only file system" and
# the build fails. Keeping the cache inside the project fixes that and makes it trivial to wipe.
#
# CMakeLists.txt uses this as the compiler launcher when it is present.
#
export CCACHE_DIR="${CCACHE_DIR:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/Cache/ccache}"
export CCACHE_BASEDIR="${CCACHE_BASEDIR:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
mkdir -p "$CCACHE_DIR" 2>/dev/null || true
exec ccache "$@"
