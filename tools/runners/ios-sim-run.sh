#!/usr/bin/env bash
# Per-binary iOS Simulator test runner (replaces thousands of per-test simctl spawns).
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: ios-sim-run.sh <ios-sim-binary> [args...]" >&2
  exit 64
fi

exe="$1"
shift

udid="${NATUI_IOS_SIM_UDID:-}"
if [[ -z "${udid}" ]]; then
  udid="$(xcrun simctl list devices available --json | /usr/bin/python3 -c '
import json, sys
data = json.load(sys.stdin)
booted = None
first_iphone = None
for runtime in sorted(data["devices"], reverse=True):
    for d in data["devices"][runtime]:
        if not d.get("isAvailable"):
            continue
        if d.get("name", "").startswith("iPhone"):
            if d.get("state") == "Booted" and booted is None:
                booted = d["udid"]
            if first_iphone is None:
                first_iphone = d["udid"]
udid = booted or first_iphone
if not udid:
    sys.exit("ios-sim-run.sh: no available iPhone simulator")
print(udid)
')"
fi

# Stage into $TMPDIR so simulator processes are never blocked by macOS TCC on ~/Documents.
stage_dir="${TMPDIR:-/tmp}/natui-ios-sim-run"
mkdir -p "${stage_dir}"
exe_stat="$(/usr/bin/stat -f '%Fm %z' "${exe}")"
exe_key="$(/usr/bin/shasum -a 256 <<< "${exe}|${exe_stat}" | cut -c1-16)"
staged_exe="${stage_dir}/${exe_key}-$(basename "${exe}")"
if [[ ! -e "${staged_exe}" ]]; then
  cp -f "${exe}" "${staged_exe}.tmp.$$"
  mv -f "${staged_exe}.tmp.$$" "${staged_exe}"
fi

# Serialize concurrent first-boot attempts when ctest runs test binaries in parallel.
lock_dir="${stage_dir}/boot-${udid}.lock"
while ! mkdir "${lock_dir}" 2>/dev/null; do
  sleep 0.2
done
trap 'rmdir "${lock_dir}" 2>/dev/null || true' EXIT

if ! xcrun simctl list devices "${udid}" | grep -q "(Booted)"; then
  xcrun simctl bootstatus "${udid}" -b > /dev/null
fi
rmdir "${lock_dir}" 2>/dev/null || true
trap - EXIT

exec xcrun simctl spawn "${udid}" "${staged_exe}" "$@"
