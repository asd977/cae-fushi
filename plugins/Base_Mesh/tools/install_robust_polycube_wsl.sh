#!/usr/bin/env bash
set -euo pipefail

# Test-only installer for the reference robustPolycube backend.
# robustPolycube is AGPLv3: use this helper for algorithm validation, not as the
# final closed-source commercial dependency.
#
# Besides upstream rb_fromscratch, this script builds rb_cae_export_blocks: a
# small CAE bridge that stops after robustPolycube's real chart_voxelisation /
# Block_decomposition stage and exports the coarse blocks for Base_Mesh preview.

ROOT="${CAE_ROBUST_POLYCUBE_ROOT:-$HOME/robustPolycube}"
BUILD="$ROOT/build_Release"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BRIDGE_SRC="$SCRIPT_DIR/robust_polycube_export_blocks.cpp"
EDIT_BRIDGE_SRC="$SCRIPT_DIR/robust_polycube_generate_edited.cpp"

sudo apt-get update
sudo apt-get install -y build-essential git ninja-build python3 python3-pip

if command -v cmake >/dev/null 2>&1; then
  CMAKE_BIN="$(command -v cmake)"
else
  CMAKE_BIN=""
fi

need_new_cmake=1
if [[ -n "$CMAKE_BIN" ]]; then
  ver="$($CMAKE_BIN --version | head -n1 | awk '{print $3}')"
  python3 - "$ver" <<'PY' && need_new_cmake=0 || true
import sys
v=tuple(int(x) for x in sys.argv[1].split('.')[:2])
raise SystemExit(0 if v >= (3,27) else 1)
PY
fi

if [[ "$need_new_cmake" -ne 0 ]]; then
  python3 -m pip install --user --upgrade 'cmake>=3.27'
  CMAKE_BIN="$HOME/.local/bin/cmake"
fi

if [[ ! -d "$ROOT/.git" ]]; then
  git clone --recurse-submodules https://github.com/fprotais/robustPolycube.git "$ROOT"
else
  # Older versions of this test installer may have appended our bridge target.
  # Only restore CMakeLists.txt when our marker is present; do not discard unrelated
  # user changes in a standalone robustPolycube checkout.
  if grep -q 'POWERCHINA-GEOCAE test bridge' "$ROOT/CMakeLists.txt" 2>/dev/null; then
    git -C "$ROOT" checkout -- CMakeLists.txt 2>/dev/null || true
  fi
  git -C "$ROOT" pull --ff-only
  git -C "$ROOT" submodule update --init --recursive
fi

if [[ ! -f "$BRIDGE_SRC" || ! -f "$EDIT_BRIDGE_SRC" ]]; then
  echo "Missing Base_Mesh Polycube bridge source(s)." >&2
  exit 1
fi

cp "$BRIDGE_SRC" "$ROOT/bin/cae_export_blocks.cpp"
cp "$EDIT_BRIDGE_SRC" "$ROOT/bin/cae_generate_edited.cpp"

# Keep the upstream checkout usable. Add only the test bridge target if absent.
CAE_PATCHED_CMAKE=0
if ! grep -q 'add_executable(rb_cae_export_blocks' "$ROOT/CMakeLists.txt" || ! grep -q 'add_executable(rb_cae_generate_edited' "$ROOT/CMakeLists.txt"; then
CAE_PATCHED_CMAKE=1
cat >> "$ROOT/CMakeLists.txt" <<'CMAKE'

# POWERCHINA-GEOCAE test bridges: expose Block_decomposition and apply UI Block interval constraints.
add_executable(rb_cae_export_blocks bin/cae_export_blocks.cpp)
target_link_libraries(rb_cae_export_blocks RB_libdeformation RB_libquantization RB_libutils)
add_executable(rb_cae_generate_edited bin/cae_generate_edited.cpp)
target_link_libraries(rb_cae_generate_edited RB_libdeformation RB_libquantization RB_libpostprocessing RB_libutils)
if(OpenMP_CXX_FOUND)
  target_link_libraries(rb_cae_export_blocks OpenMP::OpenMP_CXX)
  target_link_libraries(rb_cae_generate_edited OpenMP::OpenMP_CXX)
endif()
CMAKE
fi

"$CMAKE_BIN" -S "$ROOT" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release
"$CMAKE_BIN" --build "$BUILD" --target rb_fromscratch rb_cae_export_blocks rb_cae_generate_edited -j "$(nproc)"
# Restore upstream CMake only after the helper executable has been built. Doing
# this before `cmake --build` would let Ninja auto-regenerate and drop the target.
if [[ "$CAE_PATCHED_CMAKE" -eq 1 ]]; then
  git -C "$ROOT" checkout -- CMakeLists.txt 2>/dev/null || true
fi

find_exe() {
  local name="$1"
  if [[ -x "$BUILD/$name" ]]; then
    printf '%s\n' "$BUILD/$name"
  elif [[ -x "$BUILD/bin/$name" ]]; then
    printf '%s\n' "$BUILD/bin/$name"
  else
    return 1
  fi
}

EXE="$(find_exe rb_fromscratch || true)"
BLOCK_EXE="$(find_exe rb_cae_export_blocks || true)"
EDIT_EXE="$(find_exe rb_cae_generate_edited || true)"
if [[ -z "$EXE" || -z "$BLOCK_EXE" || -z "$EDIT_EXE" ]]; then
  echo "Build finished but one or more CAE Polycube helpers were not found." >&2
  exit 1
fi

echo
echo "robustPolycube test backend ready:"
echo "  Hex:      $EXE"
echo "  Blocks:   $BLOCK_EXE"
echo "  Edited:   $EDIT_EXE"
echo
echo "If Base_Mesh does not auto-detect them, set on Windows:"
echo "  CAE_ROBUST_POLYCUBE_WSL_EXE=$EXE"
echo "  CAE_ROBUST_POLYCUBE_BLOCK_WSL_EXE=$BLOCK_EXE"
echo "  CAE_ROBUST_POLYCUBE_EDIT_WSL_EXE=$EDIT_EXE"
