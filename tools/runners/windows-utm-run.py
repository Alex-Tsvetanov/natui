#!/usr/bin/env python3
"""Headless UTM Windows VM orchestrator for natui Win32/Direct2D builds and CTest.

Workflow:
1. Checks/starts `"WindowsVM"` via `/Applications/UTM.app/Contents/MacOS/utmctl start`
   (without `--hide`, hiding UTM afterwards via System Events AppleScript).
2. Auto-detects live guest connectivity via SSH or QEMU Guest Agent (`utmctl exec`).
3. Packages clean repo sources (excluding `.git`, `build`, `.reference`), pushes to `C:\\natui-src.tgz`
   with exact byte-size verification, extracts into `C:\\natui-src` (preserving `build\\` cache),
   ensures `C:\\natui-deps\\vcpkg`, configures + builds + runs `ctest --preset windows-winui`
   (and optional `--release`), then stops `"WindowsVM"` cleanly unless `--keep-running`.
"""
from __future__ import annotations

import argparse
import base64
import os
import re
import secrets
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path

UTMCTL = "/Applications/UTM.app/Contents/MacOS/utmctl"
REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_VM = os.environ.get("NATUI_WIN_VM", "WindowsVM")
DEFAULT_HOST = os.environ.get("NATUI_WIN_HOST", "WINDOWS-VM.local")
DEFAULT_USER = os.environ.get("NATUI_WIN_USER", "Testings-VM")

PROBE_POWERSHELL = r"""
$ErrorActionPreference = 'Continue'
Write-Output "=== HOST / OS ==="
Write-Output ("Hostname: " + $env:COMPUTERNAME)
Write-Output ("User: " + $env:USERNAME)
try {
    $os = Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber, OSArchitecture
    Write-Output ($os | Format-List | Out-String).Trim()
} catch {
    Write-Output ("OS query error: " + $_)
}
Write-Output "=== SSHD SERVICE ==="
try {
    $svc = Get-Service sshd -ErrorAction SilentlyContinue
    if ($svc) { Write-Output ("sshd: Status=" + $svc.Status + " StartType=" + $svc.StartType) }
    else { Write-Output "sshd: not installed" }
} catch { Write-Output ("sshd check error: " + $_) }

Write-Output "=== VISUAL STUDIO (vswhere) ==="
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    & $vswhere -all -products * -format json 2>&1 | Out-String | Write-Output
} else {
    Write-Output "vswhere.exe not found"
}

Write-Output "=== TOOLS / COMPILERS ==="
foreach ($cmd in @('cl.exe', 'clang-cl.exe', 'cmake.exe', 'ninja.exe', 'vcpkg.exe', 'dotnet.exe', 'git.exe', 'python.exe', 'tar.exe')) {
    $found = Get-Command $cmd -ErrorAction SilentlyContinue
    Write-Output ("PATH ${cmd}: " + $(if ($found) { $found.Source } else { "missing" }))
}
Write-Output "=== WINDOWS KITS / SDK / CPPWINRT ==="
$kitsInc = "${env:ProgramFiles(x86)}\Windows Kits\10\Include"
if (Test-Path $kitsInc) {
    Get-ChildItem $kitsInc -Directory -ErrorAction SilentlyContinue | ForEach-Object { Write-Output ("SDK Include: " + $_.Name) }
}
Get-PSDrive C | Select-Object Name, @{n='UsedGB';e={[math]::Round($_.Used/1GB,2)}}, @{n='FreeGB';e={[math]::Round($_.Free/1GB,2)}} |
    Format-Table -AutoSize | Out-String | Write-Output
"""


def encode_ps_command(script: str) -> str:
    return base64.b64encode(script.encode("utf-16-le")).decode("ascii")


def hide_utm_window() -> None:
    try:
        subprocess.run(
            ["osascript", "-e", 'tell application "System Events" to set visible of process "UTM" to false'],
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )
    except Exception:
        pass


def utm_status(vm_name: str) -> str:
    if not Path(UTMCTL).exists():
        return "missing"
    res = subprocess.run([UTMCTL, "status", vm_name], capture_output=True, text=True, check=False)
    return res.stdout.strip() if res.returncode == 0 else f"error({res.returncode}): {res.stderr.strip()}"


def utm_ips(vm_name: str) -> list[str]:
    if not Path(UTMCTL).exists():
        return []
    try:
        res = subprocess.run([UTMCTL, "ip-address", vm_name], capture_output=True, text=True, timeout=5, check=False)
    except subprocess.TimeoutExpired:
        return []
    if res.returncode != 0:
        return []
    ips = re.findall(r"\b(?:\d{1,3}\.){3}\d{1,3}\b", res.stdout)
    out: list[str] = []
    for ip in ips:
        if ip not in out and not ip.startswith("127.") and not ip.startswith("169.254."):
            out.append(ip)
    return out


def ssh_target_candidates(host: str, user: str, vm_name: str) -> list[str]:
    candidates: list[str] = []
    if host:
        candidates.append(f"{user}@{host}")
    if "winvm" not in candidates:
        candidates.append("winvm")
    for ip in utm_ips(vm_name):
        t = f"{user}@{ip}"
        if t not in candidates:
            candidates.append(t)
    return candidates


def ssh_cmd(target: str, command: str) -> list[str]:
    return [
        "ssh",
        "-o", "BatchMode=yes",
        "-o", "ConnectTimeout=5",
        "-o", "StrictHostKeyChecking=accept-new",
        target,
        command,
    ]


def probe_ssh(host: str, user: str, vm_name: str) -> str | None:
    fast_candidates: list[str] = []
    if host:
        fast_candidates.append(f"{user}@{host}")
    if "winvm" not in fast_candidates:
        fast_candidates.append("winvm")
    for target in fast_candidates:
        res = subprocess.run(
            ssh_cmd(target, "echo NATUI_WIN_SSH_OK"),
            capture_output=True,
            text=True,
            timeout=8,
            check=False,
        )
        if res.returncode == 0 and "NATUI_WIN_SSH_OK" in res.stdout:
            return target
    for target in ssh_target_candidates(host, user, vm_name):
        if target in fast_candidates:
            continue
        res = subprocess.run(
            ssh_cmd(target, "echo NATUI_WIN_SSH_OK"),
            capture_output=True,
            text=True,
            timeout=8,
            check=False,
        )
        if res.returncode == 0 and "NATUI_WIN_SSH_OK" in res.stdout:
            return target
    return None


def probe_qga(vm_name: str) -> bool:
    if not Path(UTMCTL).exists():
        return False
    res = subprocess.run(
        [UTMCTL, "exec", vm_name, "--cmd", "cmd.exe", "/c", "echo", "NATUI_WIN_QGA_OK"],
        capture_output=True,
        text=True,
        timeout=8,
        check=False,
    )
    return res.returncode == 0 and "NATUI_WIN_QGA_OK" in res.stdout


def wait_for_guest(vm_name: str, host: str, user: str, timeout_s: int = 90) -> tuple[str | None, bool]:
    deadline = time.monotonic() + timeout_s
    attempt = 0
    while time.monotonic() < deadline:
        attempt += 1
        ssh_target = probe_ssh(host, user, vm_name)
        if ssh_target is not None:
            return ssh_target, False
        if probe_qga(vm_name):
            return None, True
        if attempt == 2:
            hide_utm_window()
        time.sleep(3)
    return None, False


def run_guest_powershell(
    vm_name: str, ssh_target: str | None, ps_script: str, timeout_s: int = 120
) -> subprocess.CompletedProcess[str]:
    b64 = encode_ps_command(ps_script)
    if ssh_target is not None:
        return subprocess.run(
            ssh_cmd(ssh_target, f"powershell -NoProfile -EncodedCommand {b64}"),
            capture_output=True,
            text=True,
            timeout=timeout_s,
            check=False,
        )
    return subprocess.run(
        [UTMCTL, "exec", vm_name, "--cmd", "powershell.exe", "-NoProfile", "-EncodedCommand", b64],
        capture_output=True,
        text=True,
        timeout=timeout_s,
        check=False,
    )


def run_guest_cmd(
    vm_name: str, ssh_target: str | None, command: str, timeout_s: int = 600
) -> subprocess.CompletedProcess[str]:
    if ssh_target is not None:
        return subprocess.run(
            ssh_cmd(ssh_target, f"cmd.exe /c {command}"),
            capture_output=True,
            text=True,
            timeout=timeout_s,
            check=False,
        )
    if timeout_s <= 60:
        return subprocess.run(
            [UTMCTL, "exec", vm_name, "--cmd", "cmd.exe", "/c", command],
            capture_output=True,
            text=True,
            timeout=timeout_s,
            check=False,
        )
    # Long-running synchronous `utmctl exec` hits macOS AppleEvent RPC timeout (~120s, OSStatus -2700).
    # Launch detached via a tiny batch wrapper and poll a completion sentinel with short RPCs instead.
    job_id = secrets.token_hex(6)
    cmd_file = f"C:\\natui-job-{job_id}.cmd"
    log_file = f"C:\\natui-job-{job_id}.log"
    rc_file = f"C:\\natui-job-{job_id}.rc"
    wrapper_bat = (
        "@echo off\r\n"
        f"call {command} > \"{log_file}\" 2>&1\r\n"
        f"> \"{rc_file}\" echo %ERRORLEVEL%\r\n"
    )
    bat_b64 = base64.b64encode(wrapper_bat.encode("utf-8")).decode("ascii")
    launch_ps = (
        f"[IO.File]::WriteAllBytes('{cmd_file}', [Convert]::FromBase64String('{bat_b64}')); "
        f"Start-Process -FilePath 'cmd.exe' -ArgumentList '/c','{cmd_file}' -WindowStyle Hidden"
    )
    launch_res = run_guest_powershell(vm_name, None, launch_ps, timeout_s=30)
    if launch_res.returncode != 0:
        return launch_res

    deadline = time.monotonic() + timeout_s
    rc: int | None = None
    while time.monotonic() < deadline:
        time.sleep(5)
        poll_ps = f"if (Test-Path '{rc_file}') {{ Get-Content -Raw '{rc_file}' }} else {{ 'NATUI_JOB_RUNNING' }}"
        try:
            poll_res = run_guest_powershell(vm_name, None, poll_ps, timeout_s=20)
        except subprocess.TimeoutExpired:
            continue
        out = poll_res.stdout.strip()
        if poll_res.returncode == 0 and out and "NATUI_JOB_RUNNING" not in out:
            try:
                rc = int(out.splitlines()[0].strip())
                break
            except ValueError:
                pass

    if rc is None:
        return subprocess.CompletedProcess(
            args=[command],
            returncode=124,
            stdout="",
            stderr=f"Timed out waiting for async QGA job {job_id} after {timeout_s}s",
        )

    read_ps = (
        f"$txt = if (Test-Path '{log_file}') {{ [IO.File]::ReadAllText('{log_file}') }} else {{ '' }}; "
        f"Remove-Item -Force -ErrorAction SilentlyContinue '{cmd_file}','{log_file}','{rc_file}'; "
        f"if ($txt.Length -gt 24000) {{ $txt = $txt.Substring($txt.Length - 24000) }}; "
        f"Write-Output $txt"
    )
    read_res = run_guest_powershell(vm_name, None, read_ps, timeout_s=45)
    return subprocess.CompletedProcess(
        args=[command],
        returncode=rc,
        stdout=read_res.stdout,
        stderr=read_res.stderr,
    )


def suspend_vm(vm_name: str) -> int:
    st = utm_status(vm_name)
    if st in ("stopped", "suspended", "paused"):
        print(f"UTM VM '{vm_name}' already {st}.")
        return 0
    subprocess.run([UTMCTL, "suspend", vm_name], capture_output=True, text=True, timeout=60, check=False)
    for _ in range(15):
        st = utm_status(vm_name)
        if st in ("stopped", "suspended", "paused"):
            print(f"UTM VM '{vm_name}' status: {st}")
            return 0
        time.sleep(1)
    print(f"UTM VM '{vm_name}' status after suspend: {utm_status(vm_name)}", file=sys.stderr)
    return 1


def graceful_stop_vm(vm_name: str, host: str = DEFAULT_HOST, user: str = DEFAULT_USER) -> int:
    st = utm_status(vm_name)
    if st in ("stopped", "suspended", "paused"):
        print(f"UTM VM '{vm_name}' already {st}.")
        return 0

    ssh_target = probe_ssh(host, user, vm_name)
    if ssh_target is not None or probe_qga(vm_name):
        run_guest_cmd(vm_name, ssh_target, "shutdown.exe /s /t 0", timeout_s=15)
    else:
        subprocess.run(
            [UTMCTL, "stop", "--request", vm_name], capture_output=True, text=True, timeout=30, check=False
        )

    for _ in range(30):
        st = utm_status(vm_name)
        if st in ("stopped", "suspended", "paused"):
            print(f"UTM VM '{vm_name}' status: {st}")
            return 0
        time.sleep(2)

    print(f"Guest did not power off within 60s; suspending '{vm_name}' cleanly (never --force)...", file=sys.stderr)
    return suspend_vm(vm_name)


def check_guest(vm_name: str, host: str, user: str) -> int:
    st = utm_status(vm_name)
    print(f"UTM VM '{vm_name}' status: {st}")
    ips = utm_ips(vm_name)
    print(f"UTM ips: {ips}")
    ssh_target = probe_ssh(host, user, vm_name)
    qga_ok = probe_qga(vm_name)
    if ssh_target is not None:
        print(f"SSH reachable: {ssh_target}")
    else:
        print(f"SSH not reachable yet (tried {ssh_target_candidates(host, user, vm_name)})")
    print(f"QGA (utmctl exec) reachable: {qga_ok}")
    return 0 if (ssh_target is not None or qga_ok) else 1


def write_remote_token_via_stdin(target: str, remote_token_path: str, token: str) -> None:
    ps_script = (
        f"$p = '{remote_token_path}'; "
        "$d = Split-Path -Parent $p; New-Item -ItemType Directory -Force -Path $d | Out-Null; "
        "$t = [Console]::In.ReadToEnd().Trim(); "
        "[System.IO.File]::WriteAllText($p, $t, [System.Text.UTF8Encoding]::new($false)); "
        "icacls $p /inheritance:r /grant:r \"$($env:USERNAME):F\" \"SYSTEM:F\" | Out-Null"
    )
    proc = subprocess.run(
        ssh_cmd(target, f"powershell -NoProfile -EncodedCommand {encode_ps_command(ps_script)}"),
        input=token,
        text=True,
        capture_output=True,
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"failed to write remote token securely: {proc.stderr}")


def ensure_vm_started(vm_name: str) -> bool:
    st = utm_status(vm_name)
    if st == "started":
        hide_utm_window()
        return False
    print(f"Starting UTM VM '{vm_name}' (without --hide, hiding via System Events)...")
    res = subprocess.run([UTMCTL, "start", vm_name], capture_output=True, text=True, check=False)
    if res.returncode != 0:
        raise RuntimeError(f"utmctl start '{vm_name}' failed ({res.returncode}): {res.stderr.strip()}")
    hide_utm_window()
    time.sleep(2)
    hide_utm_window()
    return True


def push_file_to_guest(vm_name: str, ssh_target: str | None, local_path: Path, remote_path: str) -> None:
    expected_size = local_path.stat().st_size
    last_err = ""
    for attempt in range(1, 4):
        if ssh_target is not None:
            ps_mk = (
                f"$d = Split-Path -Parent '{remote_path}'; "
                "if ($d) { New-Item -ItemType Directory -Force -Path $d | Out-Null }"
            )
            run_guest_powershell(vm_name, ssh_target, ps_mk, timeout_s=30)
            remote_spec = f"{ssh_target}:{remote_path.replace(chr(92), '/')}"
            proc = subprocess.run(
                ["scp", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=accept-new",
                 str(local_path), remote_spec],
                text=True,
                capture_output=True,
                timeout=240,
                check=False,
            )
            if proc.returncode != 0:
                last_err = f"SSH upload to {remote_path} failed: {proc.stderr}"
                if attempt < 3:
                    print(f"[retry {attempt}/3] {last_err.strip()}")
                    time.sleep(1.5 * attempt)
                    continue
                raise RuntimeError(last_err)
        else:
            with local_path.open("rb") as f:
                proc = subprocess.run(
                    [UTMCTL, "file", "push", vm_name, remote_path],
                    stdin=f,
                    capture_output=True,
                    timeout=120,
                    check=False,
                )
            if proc.returncode != 0:
                last_err = f"utmctl file push to {remote_path} failed: {proc.stderr.decode(errors='replace')}"
                if attempt < 3:
                    print(f"[retry {attempt}/3] {last_err.strip()}")
                    time.sleep(1.5 * attempt)
                    continue
                raise RuntimeError(last_err)
            time.sleep(0.5)

        verify = run_guest_powershell(
            vm_name,
            ssh_target,
            f"if (Test-Path '{remote_path}') {{ (Get-Item '{remote_path}').Length }} else {{ -1 }}",
            timeout_s=120,
        )
        if verify.returncode != 0:
            last_err = f"verify file push to {remote_path} failed ({verify.returncode}): {verify.stderr.strip()}"
            if attempt < 3:
                print(f"[retry {attempt}/3] {last_err}")
                time.sleep(1.5 * attempt)
                continue
            raise RuntimeError(last_err)
        actual_str = verify.stdout.strip().splitlines()[-1].strip() if verify.stdout.strip() else "-1"
        actual_size = int(actual_str) if actual_str.lstrip("-").isdigit() else -1
        if actual_size == expected_size:
            return
        last_err = (
            f"uploaded {remote_path} size mismatch: expected {expected_size}, got {actual_size} "
            f"(stdout={verify.stdout.strip()!r}, stderr={verify.stderr.strip()!r})"
        )
        if attempt < 3:
            print(f"[retry {attempt}/3] {last_err}")
            time.sleep(1.5 * attempt)
            continue
    raise RuntimeError(last_err)


def pull_file_from_guest(vm_name: str, ssh_target: str | None, remote_path: str, local_path: Path) -> None:
    expected_size = -1
    for attempt in range(1, 4):
        size_res = run_guest_powershell(
            vm_name,
            ssh_target,
            f"if (Test-Path '{remote_path}') {{ (Get-Item '{remote_path}').Length }} else {{ -1 }}",
            timeout_s=120,
        )
        expected_str = size_res.stdout.strip().splitlines()[-1].strip() if size_res.stdout.strip() else "-1"
        expected_size = int(expected_str) if expected_str.lstrip("-").isdigit() else -1
        if expected_size >= 0:
            break
        if attempt < 3:
            print(
                f"[retry {attempt}/3] remote file not yet visible: {remote_path} "
                f"(stdout={size_res.stdout.strip()!r}, stderr={size_res.stderr.strip()!r})"
            )
            time.sleep(1.0)
    if expected_size < 0:
        raise RuntimeError(f"remote file not found: {remote_path}")

    local_path.parent.mkdir(parents=True, exist_ok=True)
    if ssh_target is not None:
        remote_spec = f"{ssh_target}:{remote_path.replace(chr(92), '/')}"
        proc = subprocess.run(
            ["scp", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=accept-new",
             remote_spec, str(local_path)],
            text=True,
            capture_output=True,
            timeout=240,
            check=False,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"SSH pull from {remote_path} failed: {proc.stderr}")
    else:
        proc = subprocess.run(
            [UTMCTL, "file", "pull", vm_name, remote_path],
            capture_output=True,
            timeout=240,
            check=False,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"utmctl file pull from {remote_path} failed: {proc.stderr.decode(errors='replace')}")
        local_path.write_bytes(proc.stdout)

    actual_size = local_path.stat().st_size
    if actual_size != expected_size:
        raise RuntimeError(
            f"downloaded {remote_path} size mismatch: expected {expected_size}, got {actual_size}"
        )


def sync_and_run_winui(
    vm_name: str,
    ssh_target: str | None,
    run_tests: bool,
    run_release: bool,
    run_parity: bool = False,
    parity_pages: str = "",
    parity_theme: str = "both",
) -> int:
    if run_parity and not (REPO_ROOT / "build" / "parity_gen" / "sources.cmake").is_file():
        print("ERROR: build/parity_gen/sources.cmake missing; generate parity sources first.", file=sys.stderr)
        return 2

    with tempfile.TemporaryDirectory(prefix="natui-win-sync-") as td:
        tgz_path = Path(td) / "natui-src.tgz"
        env = os.environ.copy()
        env["COPYFILE_DISABLE"] = "1"
        subprocess.run(
            [
                "tar",
                "-czf",
                str(tgz_path),
                "--exclude=.git",
                "--exclude=build",
                "--exclude=.reference",
                "--exclude=docs",
                "--exclude=__pycache__",
                "--exclude=*.pyc",
                "-C",
                str(REPO_ROOT),
                ".",
            ],
            env=env,
            check=True,
        )
        size_kb = tgz_path.stat().st_size / 1024.0
        print(f"Pushing clean source archive ({size_kb:.1f} KiB) -> C:\\natui-src.tgz...")
        push_file_to_guest(vm_name, ssh_target, tgz_path, r"C:\natui-src.tgz")

        parity_prep_ps = ""
        if run_parity:
            pgen_tgz = Path(td) / "natui-parity-gen.tgz"
            pres_tgz = Path(td) / "natui-parity-res.tgz"
            subprocess.run(
                ["tar", "-czf", str(pgen_tgz), "-C", str(REPO_ROOT / "build" / "parity_gen"), "."],
                env=env,
                check=True,
            )
            subprocess.run(
                [
                    "tar",
                    "-czf",
                    str(pres_tgz),
                    "-C",
                    str(REPO_ROOT / ".reference" / "maui-reference" / "app" / "Resources"),
                    ".",
                ],
                env=env,
                check=True,
            )
            print(f"Pushing parity_gen ({pgen_tgz.stat().st_size / 1024.0:.1f} KiB) & resources...")
            push_file_to_guest(vm_name, ssh_target, pgen_tgz, r"C:\natui-parity-gen.tgz")
            push_file_to_guest(vm_name, ssh_target, pres_tgz, r"C:\natui-parity-res.tgz")
            parity_prep_ps = r"""
if (Test-Path 'C:\natui-src\build\parity_gen') { Remove-Item -Recurse -Force 'C:\natui-src\build\parity_gen' }
New-Item -ItemType Directory -Force -Path 'C:\natui-src\build\parity_gen' | Out-Null
& tar.exe -xzf 'C:\natui-parity-gen.tgz' -C 'C:\natui-src\build\parity_gen'
if ($LASTEXITCODE -ne 0) { throw "parity_gen tar extract failed with $LASTEXITCODE" }
if (Test-Path 'C:\natui-parity-resources') { Remove-Item -Recurse -Force 'C:\natui-parity-resources' }
New-Item -ItemType Directory -Force -Path 'C:\natui-parity-resources' | Out-Null
& tar.exe -xzf 'C:\natui-parity-res.tgz' -C 'C:\natui-parity-resources'
if ($LASTEXITCODE -ne 0) { throw "parity resources tar extract failed with $LASTEXITCODE" }
"""

        prep_ps = (
            r"""
$ErrorActionPreference = 'Stop'
if (-not (Test-Path 'C:\natui-src')) {
    New-Item -ItemType Directory -Force -Path 'C:\natui-src' | Out-Null
}
Get-ChildItem -Path 'C:\natui-src' -Force | Where-Object { $_.Name -ne 'build' } | Remove-Item -Recurse -Force
& tar.exe -xzf 'C:\natui-src.tgz' -C 'C:\natui-src'
if ($LASTEXITCODE -ne 0) { throw "tar extract failed with $LASTEXITCODE" }
"""
            + parity_prep_ps
            + r"""
if (-not (Test-Path 'C:\natui-deps')) {
    New-Item -ItemType Directory -Force -Path 'C:\natui-deps' | Out-Null
}
if (-not (Test-Path 'C:\natui-deps\vcpkg\ports')) {
    if (Test-Path 'C:\natui-deps\vcpkg') {
        Remove-Item -Recurse -Force 'C:\natui-deps\vcpkg'
    }
    & git.exe clone --depth=1 https://github.com/microsoft/vcpkg 'C:\natui-deps\vcpkg'
    if ($LASTEXITCODE -ne 0) { throw "vcpkg git clone failed with $LASTEXITCODE" }
}
if (Test-Path 'C:\natui-deps\vcpkg\buildtrees\detect_compiler') {
    Remove-Item -Recurse -Force 'C:\natui-deps\vcpkg\buildtrees\detect_compiler'
}
if (-not (Test-Path 'C:\natui-deps\vcpkg\vcpkg.exe')) {
    & cmd.exe /c 'C:\natui-deps\vcpkg\bootstrap-vcpkg.bat' -disableMetrics
    if ($LASTEXITCODE -ne 0) { throw "bootstrap-vcpkg.bat failed with $LASTEXITCODE" }
}
New-Item -ItemType File -Force -Path 'C:\natui-deps\vcpkg\vcpkg.disable-metrics' | Out-Null
Write-Output 'NATUI_WIN_PREP_OK'
"""
        )
        print("Extracting C:\\natui-src (preserving build\\) and verifying C:\\natui-deps\\vcpkg...")
        prep_res = run_guest_powershell(vm_name, ssh_target, prep_ps, timeout_s=240)
        print(prep_res.stdout)
        if prep_res.returncode != 0 or "NATUI_WIN_PREP_OK" not in prep_res.stdout:
            if prep_res.stderr.strip():
                print(prep_res.stderr, file=sys.stderr)
            return prep_res.returncode or 1

        test_block = ""
        if run_tests:
            test_block = "\r\n".join([
                "echo === Building Windows WinUI3 Debug ===",
                "cmake --build --preset windows-winui",
                "if errorlevel 1 exit /b 1",
                "echo === Running Windows CTest ===",
                "ctest --preset windows-winui --output-on-failure -V",
                "if errorlevel 1 exit /b 1",
            ])

        parity_block = ""
        if run_parity:
            runner_args = (
                "--out-dir C:\\natui-parity-out "
                "--asset-root C:\\natui-parity-resources "
                "--width 1024 --height 799 --top-inset 0 --scale 1 --ui-scale 1 "
                f"--theme {parity_theme}"
            )
            if parity_pages:
                runner_args += f" --pages {parity_pages}"
            parity_block = "\r\n".join([
                "echo === Building Windows Parity Runner ===",
                "cmake --build --preset windows-winui --target natui_parity_runner",
                "if errorlevel 1 exit /b 1",
                "if exist C:\\natui-parity-out rmdir /s /q C:\\natui-parity-out",
                "mkdir C:\\natui-parity-out",
                "if exist C:\\natui-parity-out.tgz del /f /q C:\\natui-parity-out.tgz",
                "echo === Running Windows Parity Capture ===",
                f"C:\\natui-src\\build\\windows-winui\\tools\\parity\\natui_parity_runner.exe {runner_args}",
                "if errorlevel 1 exit /b 1",
                "tar.exe -czf C:\\natui-parity-out.tgz -C C:\\natui-parity-out .",
                "if errorlevel 1 exit /b 1",
            ])

        release_block = ""
        if run_release:
            release_block = "\r\n".join([
                "echo === Configuring Windows WinUI3 Release ===",
                "cmake --preset windows-winui-release",
                "if errorlevel 1 exit /b 1",
                "echo === Building Windows WinUI3 Release ===",
                "cmake --build --preset windows-winui-release",
                "if errorlevel 1 exit /b 1",
            ])

        cmd_script = "\r\n".join([
            "@echo off",
            "setlocal EnableExtensions",
            "call \"C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\VC\\Auxiliary\\Build\\vcvarsall.bat\" arm64",
            "if errorlevel 1 exit /b 1",
            "set \"PATH=C:\\Program Files (x86)\\Microsoft Visual Studio\\18\\BuildTools\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\Ninja;C:\\Program Files\\CMake\\bin;%PATH%\"",
            "set \"VCPKG_ROOT=C:\\natui-deps\\vcpkg\"",
            "set \"VCPKG_DEFAULT_TRIPLET=arm64-windows\"",
            "set \"VCPKG_DEFAULT_HOST_TRIPLET=arm64-windows\"",
            "set \"VCPKG_DISABLE_METRICS=1\"",
            "cd /d C:\\natui-src",
            "if errorlevel 1 exit /b 1",
            "where cmake",
            "where ninja",
            "where cl",
            "echo === Configuring Windows WinUI3 Debug ===",
            "cmake --preset windows-winui",
            "if errorlevel 1 (",
            "  echo === Configure failed: dumping detect_compiler / vcpkg logs ===",
            "  if exist \"C:\\natui-deps\\vcpkg\\buildtrees\\detect_compiler\\config-arm64-windows-out.log\" type \"C:\\natui-deps\\vcpkg\\buildtrees\\detect_compiler\\config-arm64-windows-out.log\"",
            "  if exist \"C:\\natui-deps\\vcpkg\\buildtrees\\detect_compiler\\config-arm64-windows-err.log\" type \"C:\\natui-deps\\vcpkg\\buildtrees\\detect_compiler\\config-arm64-windows-err.log\"",
            "  if exist \"C:\\natui-src\\build\\windows-winui\\vcpkg-manifest-install.log\" type \"C:\\natui-src\\build\\windows-winui\\vcpkg-manifest-install.log\"",
            "  exit /b 1",
            ")",
            test_block,
            parity_block,
            release_block,
            "echo === NATUI_WIN_BUILD_TEST_OK ===",
        ])
        cmd_local = Path(td) / "natui-run.cmd"
        with cmd_local.open("w", encoding="utf-8", newline="") as cf:
            cf.write(cmd_script)
        push_file_to_guest(vm_name, ssh_target, cmd_local, r"C:\natui-run.cmd")

        print("Running MSVC / Ninja / vcpkg CMake configure, build, and CTest inside WindowsVM...")
        run_res = run_guest_cmd(vm_name, ssh_target, r"C:\natui-run.cmd", timeout_s=900)
        print(run_res.stdout)
        if run_res.stderr.strip():
            print(run_res.stderr, file=sys.stderr)
        if run_res.returncode != 0 or "NATUI_WIN_BUILD_TEST_OK" not in run_res.stdout:
            return run_res.returncode or 1

        if run_parity:
            out_tgz = Path(td) / "natui-parity-out.tgz"
            print("Pulling Windows parity captures C:\\natui-parity-out.tgz...")
            pull_file_from_guest(vm_name, ssh_target, r"C:\natui-parity-out.tgz", out_tgz)
            dest_dir = REPO_ROOT / "build" / "parity" / "captures" / "windows"
            if dest_dir.exists() and not parity_pages:
                for p in dest_dir.glob("*.png"):
                    p.unlink()
            dest_dir.mkdir(parents=True, exist_ok=True)
            subprocess.run(["tar", "-xzf", str(out_tgz), "-C", str(dest_dir)], check=True)
            png_count = len(list(dest_dir.glob("*.png")))
            print(f"[parity-win] extracted {png_count} PNGs -> {dest_dir}")
        return 0


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--vm", default=DEFAULT_VM)
    p.add_argument("--host", default=DEFAULT_HOST)
    p.add_argument("--user", default=DEFAULT_USER)
    p.add_argument("--check", action="store_true")
    p.add_argument("--probe", action="store_true")
    p.add_argument("--run", action="store_true")
    p.add_argument("--release", action="store_true")
    p.add_argument("--parity", action="store_true")
    p.add_argument("--parity-pages", default="")
    p.add_argument("--parity-theme", default="both")
    p.add_argument("--stop", action="store_true")
    p.add_argument("--keep-running", action="store_true")
    args = p.parse_args(argv)

    if args.stop:
        return graceful_stop_vm(args.vm, args.host, args.user)

    if args.check or (not args.run and not args.probe and not args.parity):
        return check_guest(args.vm, args.host, args.user)

    try:
        ensure_vm_started(args.vm)
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    try:
        ssh_target, qga_ok = wait_for_guest(args.vm, args.host, args.user, timeout_s=180)
        print(f"UTM VM '{args.vm}' status: {utm_status(args.vm)}")
        print(f"utmctl ip-address: {utm_ips(args.vm)}")
        print(f"Transport resolved: ssh={ssh_target}, qga={qga_ok}")
        if ssh_target is None and not qga_ok:
            print("ERROR: Neither SSH nor QGA responded within 180s.", file=sys.stderr)
            return 1

        if args.probe:
            proc = run_guest_powershell(args.vm, ssh_target, PROBE_POWERSHELL)
            print(proc.stdout)
            if proc.stderr.strip():
                print("=== GUEST STDERR ===", file=sys.stderr)
                print(proc.stderr, file=sys.stderr)
            return proc.returncode

        if ssh_target is not None:
            token = secrets.token_hex(32)
            write_remote_token_via_stdin(ssh_target, r"C:\natui-agent\token.txt", token)
        return sync_and_run_winui(
            args.vm,
            ssh_target,
            run_tests=args.run,
            run_release=args.release,
            run_parity=args.parity,
            parity_pages=args.parity_pages,
            parity_theme=args.parity_theme,
        )
    finally:
        if not args.keep_running:
            suspend_vm(args.vm)


if __name__ == "__main__":
    raise SystemExit(main())
