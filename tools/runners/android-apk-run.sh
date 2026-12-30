#!/usr/bin/env bash
# Fast Android NDK / Instrumentation APK runner for natui.
# - Auto-discovers Android SDK at $ANDROID_HOME or /opt/homebrew/share/android-commandlinetools.
# - For executable binaries: stages onto /data/local/tmp/natui-tests/ once per binary and runs via adb shell.
# - For shared test libraries (*_apk_tests.so / libnatui_android_tests.so): packages a minimal Instrumentation
#   APK using javac + aapt2 + d8 + apksigner so real Android widgets run under a real app UID (no uid-2000 SecurityException!).
set -euo pipefail

if [[ $# -lt 1 ]]; then
  echo "usage: android-apk-run.sh <native-exe-or-so> [args...]" >&2
  exit 64
fi

target="$1"
shift
[[ -e "${target}" ]] || { echo "android-apk-run.sh: missing target: ${target}" >&2; exit 66; }

# Resolve Android SDK cleanly (never rely on stale $ANDROID_HOME).
sdk_root=""
for cand in "${ANDROID_HOME:-}" "/opt/homebrew/share/android-commandlinetools" "$HOME/Library/Android/sdk"; do
  if [[ -n "${cand}" && -x "${cand}/platform-tools/adb" ]]; then
    sdk_root="${cand}"
    break
  fi
done
[[ -n "${sdk_root}" ]] || { echo "android-apk-run.sh: adb not found under ANDROID_HOME or Homebrew SDK" >&2; exit 69; }

adb_bin="${sdk_root}/platform-tools/adb"
emu_bin="${sdk_root}/emulator/emulator"

# Ensure an emulator or device is booted and ready (serialized across parallel ctest workers).
serial="${NATUI_ANDROID_SERIAL:-}"
if [[ -z "${serial}" ]]; then
  lock_dir="${TMPDIR:-/tmp}/natui-android-boot.lock"
  while ! mkdir "${lock_dir}" 2>/dev/null; do
    sleep 0.2
  done
  trap 'rmdir "${lock_dir}" 2>/dev/null || true' EXIT

  serial="$("${adb_bin}" devices | awk 'NR>1 && $2=="device" {print $1; exit}')"
  if [[ -z "${serial}" ]]; then
    avd="${NATUI_ANDROID_AVD:-maui-test}"
    if [[ -x "${emu_bin}" ]]; then
      echo "android-apk-run.sh: booting headless AVD '${avd}'..." >&2
      nohup "${emu_bin}" -avd "${avd}" -no-window -no-audio -no-boot-anim -gpu "${NATUI_ANDROID_GPU:-host}" >/dev/null 2>&1 &
      "${adb_bin}" wait-for-device
      serial="$("${adb_bin}" devices | awk 'NR>1 && $2=="device" {print $1; exit}')"
    fi
  fi
  if [[ -n "${serial}" ]]; then
    for _ in $(seq 1 90); do
      boot="$("${adb_bin}" -s "${serial}" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r' || true)"
      uid="$("${adb_bin}" -s "${serial}" shell am get-current-user 2>/dev/null | tr -d '\r' || true)"
      if [[ "${boot}" == "1" && "${uid}" =~ ^[0-9]+$ ]]; then
        break
      fi
      sleep 1
    done
  fi
  rmdir "${lock_dir}" 2>/dev/null || true
  trap - EXIT
fi
[[ -n "${serial}" ]] || { echo "android-apk-run.sh: no booted Android device/emulator" >&2; exit 69; }

# Mode 1: Shared library (.so) -> package + run inside real Instrumentation Test APK.
if [[ "${target}" == *.so ]]; then
  script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  repo_root="$(cd "${script_dir}/../.." && pwd)"
  apk_helper="${repo_root}/src/platform/android/testhost"
  android_jar="${sdk_root}/platforms/android-34/android.jar"
  build_tools=""
  for bt in "${sdk_root}"/build-tools/*; do
    [[ -x "${bt}/aapt2" && -x "${bt}/d8" && -x "${bt}/apksigner" && -x "${bt}/zipalign" ]] && build_tools="${bt}"
  done
  [[ -f "${android_jar}" && -n "${build_tools}" ]] || {
    echo "android-apk-run.sh: missing android-34 platform or build-tools under ${sdk_root}" >&2
    exit 69
  }

  work_dir="$(dirname "${target}")/apk_stage_$(basename "${target}" .so)"
  rm -rf "${work_dir}"
  mkdir -p "${work_dir}/classes" "${work_dir}/lib/arm64-v8a" "${work_dir}/dex"
  cp -f "${target}" "${work_dir}/lib/arm64-v8a/libnatui_tests.so"

  java_sources=()
  while IFS= read -r -d '' jf; do
    java_sources+=("${jf}")
  done < <(find "${repo_root}/src/platform/android/java" "${apk_helper}" -name '*.java' -print0)

  /usr/bin/javac --release 17 -classpath "${android_jar}" -d "${work_dir}/classes" "${java_sources[@]}"
  class_files=()
  while IFS= read -r -d '' cf; do
    class_files+=("${cf}")
  done < <(find "${work_dir}/classes" -name '*.class' -print0)
  "${build_tools}/d8" --release --lib "${android_jar}" --min-api 24 --output "${work_dir}/dex" "${class_files[@]}"

  "${build_tools}/aapt2" link \
    -o "${work_dir}/base.apk" \
    --manifest "${apk_helper}/AndroidManifest.xml" \
    -I "${android_jar}" \
    --min-sdk-version 24 \
    --target-sdk-version 34

  python3 - "${work_dir}/base.apk" "${work_dir}/dex/classes.dex" "${work_dir}/lib/arm64-v8a/libnatui_tests.so" <<'PY'
import sys, zipfile
apk_path, dex_path, so_path = sys.argv[1:4]
with zipfile.ZipFile(apk_path, "a") as zf:
    zf.write(dex_path, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
    zf.write(so_path, "lib/arm64-v8a/libnatui_tests.so", compress_type=zipfile.ZIP_STORED)
PY

  "${build_tools}/zipalign" -f -p 4 "${work_dir}/base.apk" "${work_dir}/aligned.apk"

  keystore="${HOME}/.android/debug.keystore"
  if [[ ! -f "${keystore}" ]]; then
    mkdir -p "${HOME}/.android"
    /usr/bin/keytool -genkeypair -v -keystore "${keystore}" -storepass android -alias androiddebugkey \
      -keypass android -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
  fi
  "${build_tools}/apksigner" sign --ks "${keystore}" --ks-pass pass:android --key-pass pass:android \
    --out "${work_dir}/tests.apk" "${work_dir}/aligned.apk"

  "${adb_bin}" -s "${serial}" install -r -t "${work_dir}/tests.apk" >/dev/null
  am_cmd="am instrument --user 0 -w -e gtest_filter '${NATUI_GTEST_FILTER:-*}'"
  if [[ -n "${NATUI_PARITY_OUT:-}" ]]; then
    am_cmd+=" -e parity_out '${NATUI_PARITY_OUT}'"
  fi
  if [[ -n "${NATUI_PARITY_ASSETS:-}" ]]; then
    am_cmd+=" -e parity_assets '${NATUI_PARITY_ASSETS}'"
  fi
  if [[ -n "${NATUI_PARITY_PAGES:-}" ]]; then
    am_cmd+=" -e parity_pages '${NATUI_PARITY_PAGES}'"
  fi
  am_cmd+=" dev.natui.testhost/dev.natui.testhost.NatuiInstrumentation"
  out="$("${adb_bin}" -s "${serial}" shell "${am_cmd}")"
  echo "${out}"
  grep -q "OK (1 test)" <<<"${out}" && exit 0
  exit 1
fi

# Mode 2: Native executable -> push once per binary hash and execute directly.
device_dir="/data/local/tmp/natui-tests"
"${adb_bin}" -s "${serial}" shell "mkdir -p '${device_dir}'" >/dev/null
bin_hash="$(/usr/bin/shasum -a 256 "${target}" | cut -c1-16)"
remote_bin="${device_dir}/${bin_hash}-$(basename "${target}")"
if ! "${adb_bin}" -s "${serial}" shell "test -x '${remote_bin}'" >/dev/null 2>&1; then
  "${adb_bin}" -s "${serial}" push "${target}" "${remote_bin}" >/dev/null
  "${adb_bin}" -s "${serial}" shell "chmod 755 '${remote_bin}'" >/dev/null
fi

exec "${adb_bin}" -s "${serial}" shell "'${remote_bin}'" "$@"
