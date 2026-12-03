#!/usr/bin/env bash
set -euo pipefail

ROOT="${1:-$HOME/validity-first-polycube-labeling}"
BUILD="$ROOT/build_Release"
REPO="https://github.com/LIHPC-Computational-Geometry/validity-first-polycube-labeling.git"

for cmd in git cmake python3; do
  command -v "$cmd" >/dev/null 2>&1 || { echo "Missing dependency: $cmd" >&2; exit 2; }
done

if [ ! -d "$ROOT/.git" ]; then
  git clone --depth 1 --recurse-submodules --shallow-submodules "$REPO" "$ROOT"
else
  # Only the pinned revisions are required for a build.  Avoid downloading the
  # complete histories of geogram/fmt, which is particularly slow across WSL.
  git -C "$ROOT" submodule update --init --recursive --depth 1
fi

# The upstream README currently asks users to expose MeshHalfedges internals
# to derived code. Apply exactly that small source patch if it is still needed.
TARGET="$ROOT/ext/geogram/src/lib/geogram/mesh/mesh_halfedges.h"
python3 - "$TARGET" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text()
needle='''        void move_to_opposite(Halfedge& H) const;\n\n    private:\n        Mesh& mesh_;'''
repl='''        void move_to_opposite(Halfedge& H) const;\n\n    protected:\n        Mesh& mesh_;'''
if needle in s:
    p.write_text(s.replace(needle,repl,1))
    print('Patched geogram MeshHalfedges private -> protected')
else:
    print('Geogram patch already applied or upstream layout changed; continuing')
PY

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release
CPU_COUNT="$(nproc 2>/dev/null || echo 4)"
if [ "$CPU_COUNT" -gt 4 ]; then CPU_COUNT=4; fi
cmake --build "$BUILD" --parallel "$CPU_COUNT"

EXE="$BUILD/bin/automatic_polycube"
if [ ! -x "$EXE" ]; then
  echo "Build finished but $EXE was not found" >&2
  exit 3
fi

# Root-based WSL installations are common on development machines.  Publishing
# the executable on PATH also lets already-running Windows clients discover it
# without depending on the login shell's HOME value.
if [ "$(id -u)" -eq 0 ]; then
  ln -sfn "$EXE" /usr/local/bin/automatic_polycube
fi

echo
echo "automatic_polycube ready: $EXE"
echo "Base_Mesh auto-detects this default path."
echo "If you use another location, set Windows environment variable:"
echo "  CAE_POLYCUBE_WSL_EXE=$EXE"
