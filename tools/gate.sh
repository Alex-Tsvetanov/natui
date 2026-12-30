#!/usr/bin/env bash
# Multi-OS verification gate for natui. Honors -j for BOTH cmake --build and ctest.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${here}"
export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/vcpkg}"
export CCACHE_MAXSIZE="${NATUI_CCACHE_MAXSIZE:-30G}"

ALL_LANES=(headless headless-release tidy asan-ubsan tsan maccatalyst maccatalyst-release ios android windows-mingw linux-gtk4 linux-msan windows-winui)
BUILD_ONLY_LANES=" headless-release tidy maccatalyst-release linux-gtk4-release ios-release android-release windows-winui-release "

clean=0
build_only=0
keep_going=0
jobs=""
lanes=()

while [[ $# -gt 0 ]]; do
  case "$1" in
    --fast)         lanes=(headless tidy asan-ubsan maccatalyst) ;;
    --all)          lanes=(headless headless-release tidy asan-ubsan tsan maccatalyst ios android windows-mingw linux-gtk4 linux-msan) ;;
    --clean)        clean=1 ;;
    --build-only)   build_only=1 ;;
    -k|--keep-going) keep_going=1 ;;
    -j|--jobs)      jobs="$2"; shift ;;
    -j*)            jobs="${1#-j}" ;;
    -h|--help)
      echo "Usage: tools/gate.sh [--fast|--all] [--clean] [--build-only] [-k] [-j N] [lanes...]"
      exit 0 ;;
    -*)
      echo "gate.sh: unknown option '$1'" >&2
      exit 64 ;;
    *)
      lanes+=("$1") ;;
  esac
  shift
done

[[ -z "${jobs}" ]] && jobs="$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)"
[[ ${#lanes[@]} -eq 0 ]] && lanes=(headless tidy asan-ubsan tsan maccatalyst ios)

declare -a results
overall_rc=0
gate_start=${SECONDS}

for lane in "${lanes[@]}"; do
  lane_start=${SECONDS}
  status="ok"
  echo
  echo "================ lane: ${lane} ================"

  if [[ "${lane}" == "linux-gtk4" || "${lane}" == "linux-msan" ]]; then
    if [[ "$(uname -s)" == "Darwin" ]]; then
      mode="${lane#linux-}"
      if ! "${here}/tools/runners/linux-lima-run.sh" "${mode}"; then
        status="lima-FAILED"
      fi
      elapsed=$(( SECONDS - lane_start ))
      results+=("$(printf '%-20s %-24s %4ds' "${lane}" "${status}" "${elapsed}")")
      [[ "${status}" == *FAILED* ]] && overall_rc=1
      continue
    fi
  fi

  if [[ "${lane}" == "windows-winui" && "$(uname -s)" == "Darwin" ]]; then
    if ! python3 "${here}/tools/runners/windows-utm-run.py" --run; then
      status="windows-vm-FAILED"
    fi
    elapsed=$(( SECONDS - lane_start ))
    results+=("$(printf '%-20s %-24s %4ds' "${lane}" "${status}" "${elapsed}")")
    [[ "${status}" == *FAILED* ]] && overall_rc=1
    continue
  fi

  if [[ ${clean} -eq 1 ]]; then
    rm -rf "build/${lane}"
  fi

  if ! cmake --preset "${lane}"; then
    status="configure-FAILED"
  fi
  if [[ "${status}" == "ok" ]]; then
    if ! cmake --build --preset "${lane}" -j "${jobs}"; then
      status="build-FAILED"
    fi
  fi
  if [[ "${status}" == "ok" && ${build_only} -eq 0 ]]; then
    if [[ "${BUILD_ONLY_LANES}" == *" ${lane} "* ]]; then
      status="ok (build-only)"
    elif ! ctest --preset "${lane}" -j "${jobs}" --output-on-failure; then
      status="ctest-FAILED"
    fi
  fi

  elapsed=$(( SECONDS - lane_start ))
  results+=("$(printf '%-20s %-24s %4ds' "${lane}" "${status}" "${elapsed}")")
  if [[ "${status}" == *FAILED* ]]; then
    overall_rc=1
    if [[ ${keep_going} -eq 0 ]]; then
      echo "gate.sh: ${lane} ${status} — stopping" >&2
      break
    fi
  fi
done

echo
echo "==================== gate summary ===================="
printf '  %s\n' "${results[@]}"
echo "  ----"
printf '  total %ds\n' "$(( SECONDS - gate_start ))"
[[ ${overall_rc} -eq 0 ]] && echo "  RESULT: PASS" || echo "  RESULT: FAIL"
exit "${overall_rc}"
