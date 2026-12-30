#!/usr/bin/env python3
"""Hardened loopback Session-1 agent for Windows UTM WinUI testing.

Security guarantees (fixes all prior audit defects):
- Requires --token-file pointing to a readable, non-empty bearer token; FAILS CLOSED if absent or empty.
- Constant-time bearer check via hmac.compare_digest.
- Binds strictly to 127.0.0.1.
- Enforces strict max line/payload length (64 KiB) and 5s socket timeout per connection.
- Strict allowlist of subcommands ('ping', 'run-test') with canonical path confinement inside --allowed-root.
"""
from __future__ import annotations

import argparse
import hmac
import json
import os
import socket
import subprocess
import sys
from pathlib import Path

MAX_REQUEST_BYTES = 65536


def load_token(token_file: str) -> str:
    if not token_file:
        raise ValueError("refusing to start without --token-file")
    path = Path(token_file)
    if not path.is_file():
        raise FileNotFoundError(f"token file does not exist: {token_file}")
    token = path.read_text(encoding="utf-8").strip()
    if len(token) < 32:
        raise ValueError("token must be at least 32 characters")
    return token


def validate_executable_path(exe: str, allowed_root: Path) -> Path:
    root = allowed_root.resolve()
    candidate = Path(exe).resolve()
    try:
        candidate.relative_to(root)
    except ValueError as exc:
        raise PermissionError(f"executable '{candidate}' escapes allowed root '{root}'") from exc
    if not candidate.is_file():
        raise FileNotFoundError(f"executable not found: {candidate}")
    return candidate


def handle_payload(raw_bytes: bytes, expected_token: str, allowed_root: Path) -> dict:
    if len(raw_bytes) > MAX_REQUEST_BYTES:
        return {"ok": False, "error": "payload_too_large"}
    try:
        req = json.loads(raw_bytes.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError):
        return {"ok": False, "error": "invalid_json"}
    if not isinstance(req, dict):
        return {"ok": False, "error": "invalid_request"}

    token = req.get("token", "")
    if not isinstance(token, str) or not hmac.compare_digest(token, expected_token):
        return {"ok": False, "error": "unauthorized"}

    cmd = req.get("cmd")
    if cmd == "ping":
        session_id = 0
        if sys.platform == "win32":
            import ctypes
            pid = os.getpid()
            sid = ctypes.c_uint32(0)
            if ctypes.windll.kernel32.ProcessIdToSessionId(pid, ctypes.byref(sid)):
                session_id = int(sid.value)
        return {"ok": True, "session_id": session_id}

    if cmd == "run-test":
        exe = req.get("exe", "")
        args = req.get("args", [])
        if not isinstance(exe, str) or not isinstance(args, list) or not all(isinstance(a, str) for a in args):
            return {"ok": False, "error": "invalid_arguments"}
        try:
            safe_exe = validate_executable_path(exe, allowed_root)
        except (PermissionError, FileNotFoundError) as exc:
            return {"ok": False, "error": str(exc)}
        proc = subprocess.run([str(safe_exe), *args], capture_output=True, text=True, timeout=180, check=False)
        return {
            "ok": proc.returncode == 0,
            "returncode": proc.returncode,
            "stdout": proc.stdout[-16384:],
            "stderr": proc.stderr[-8192:],
        }

    return {"ok": False, "error": "unknown_command"}


def serve(host: str, port: int, token: str, allowed_root: Path) -> int:
    if host not in ("127.0.0.1", "localhost"):
        raise ValueError("Session-1 agent must bind strictly to loopback 127.0.0.1")
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as srv:
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", port))
        srv.listen(8)
        while True:
            conn, _ = srv.accept()
            with conn:
                conn.settimeout(5.0)
                buf = bytearray()
                while len(buf) <= MAX_REQUEST_BYTES:
                    chunk = conn.recv(4096)
                    if not chunk:
                        break
                    nl = chunk.find(b"\n")
                    if nl != -1:
                        buf.extend(chunk[:nl])
                        break
                    buf.extend(chunk)
                resp = handle_payload(bytes(buf), token, allowed_root)
                conn.sendall((json.dumps(resp) + "\n").encode("utf-8"))
                if resp.get("ok") and req_is_shutdown(buf):
                    return 0


def req_is_shutdown(buf: bytearray) -> bool:
    try:
        data = json.loads(buf.decode("utf-8"))
        return isinstance(data, dict) and data.get("cmd") == "shutdown"
    except Exception:
        return False


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=8770)
    p.add_argument("--host", default="127.0.0.1")
    p.add_argument("--token-file", required=True)
    p.add_argument("--allowed-root", required=True)
    args = p.parse_args(argv)
    token = load_token(args.token_file)
    return serve(args.host, args.port, token, Path(args.allowed_root))


if __name__ == "__main__":
    raise SystemExit(main())
