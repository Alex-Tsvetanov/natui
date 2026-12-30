#!/usr/bin/env bash
# Windowed iOS Simulator .app runner (installs and launches with UIApplicationMain / live UIWindow).
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: ios-sim-app-run.sh <path/to/app.app> [args...]" >&2
  exit 64
fi

app="$1"
shift

if [[ ! -d "${app}" ]]; then
  echo "ios-sim-app-run.sh: app bundle not found: ${app}" >&2
  exit 66
fi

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
    sys.exit("ios-sim-app-run.sh: no available iPhone simulator")
print(udid)
')"
fi

# Stage into $TMPDIR so simulator processes are never blocked by macOS TCC on ~/Documents.
stage_dir="${TMPDIR:-/tmp}/natui-ios-sim-app"
mkdir -p "${stage_dir}"
exe_name="$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "${app}/Info.plist")"
exe_stat="$(/usr/bin/stat -f '%Fm %z' "${app}/${exe_name}")"
app_key="$(/usr/bin/shasum -a 256 <<< "${app}|${exe_stat}" | cut -c1-16)"
staged_app="${stage_dir}/${app_key}-$(basename "${app}")"
if [[ ! -d "${staged_app}" ]]; then
  tmp_app="${staged_app}.tmp.$$"
  rm -rf "${tmp_app}"
  cp -R "${app}" "${tmp_app}"
  mv -f "${tmp_app}" "${staged_app}"
fi

bid="$(/usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "${staged_app}/Info.plist")"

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

xcrun simctl terminate "${udid}" "${bid}" 2>/dev/null || true
xcrun simctl install "${udid}" "${staged_app}"
exec xcrun simctl launch --console-pty "${udid}" "${bid}" "$@"
