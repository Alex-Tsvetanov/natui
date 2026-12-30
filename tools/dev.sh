#!/usr/bin/env bash
# Fast incremental inner dev loop for natui: rebuild + targeted ctest on ONE preset.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${here}"
export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/vcpkg}"
export CCACHE_MAXSIZE="${NATUI_CCACHE_MAXSIZE:-30G}"

preset="headless"
target=""
jobs=""
reconfigure=0
regex=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    -p|--preset)      preset="$2"; shift ;;
    -t|--target)      target="$2"; shift ;;
    -j|--jobs)        jobs="$2"; shift ;;
    -c|--reconfigure) reconfigure=1 ;;
    -h|--help)
      echo "Usage: tools/dev.sh [-p preset] [-t target] [-j jobs] [-c] [ctest-regex]"
      exit 0 ;;
    -*)
      echo "dev.sh: unknown option '$1'" >&2
      exit 64 ;;
    *)
      regex="$1" ;;
  esac
  shift
done

[[ -z "${jobs}" ]] && jobs="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"

if [[ ${reconfigure} -eq 1 || ! -f "build/${preset}/CMakeCache.txt" ]]; then
  cmake --preset "${preset}"
fi

if [[ -n "${target}" ]]; then
  cmake --build --preset "${preset}" -j "${jobs}" --target "${target}"
else
  cmake --build --preset "${preset}" -j "${jobs}"
fi

# Build-only / cross-check presets without host-runnable testPresets:
case "${preset}" in
  tidy|*-release)
    exit 0 ;;
esac

ctest_args=(--preset "${preset}" -j "${jobs}" --output-on-failure)
[[ -n "${regex}" ]] && ctest_args+=(-R "${regex}")
ctest "${ctest_args[@]}"
