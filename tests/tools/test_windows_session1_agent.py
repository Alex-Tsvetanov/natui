from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "runners"))
import windows_session1_agent as agent


class WindowsSession1AgentTest(unittest.TestCase):
    def test_load_token_fails_closed_when_missing_or_short(self) -> None:
        with self.assertRaises(ValueError):
            agent.load_token("")
        with tempfile.NamedTemporaryFile("w", delete=False) as tf:
            tf.write("short")
            p = Path(tf.name)
        try:
            with self.assertRaises(ValueError):
                agent.load_token(str(p))
        finally:
            p.unlink(missing_ok=True)

    def test_rejects_unauthorized_and_traversal_and_oversize(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            tok = "a" * 64
            bad_auth = json.dumps({"token": "wrong", "cmd": "ping"}).encode()
            self.assertEqual(agent.handle_payload(bad_auth, tok, root)["error"], "unauthorized")

            trav = json.dumps({"token": tok, "cmd": "run-test", "exe": "/bin/sh", "args": []}).encode()
            self.assertIn("escapes allowed root", agent.handle_payload(trav, tok, root)["error"])

            huge = b"x" * (agent.MAX_REQUEST_BYTES + 1)
            self.assertEqual(agent.handle_payload(huge, tok, root)["error"], "payload_too_large")

            ok_ping = json.dumps({"token": tok, "cmd": "ping"}).encode()
            self.assertTrue(agent.handle_payload(ok_ping, tok, root)["ok"])


if __name__ == "__main__":
    unittest.main()
