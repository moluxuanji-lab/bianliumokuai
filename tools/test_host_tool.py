# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline regression tests for tools/host_tool.py codec vectors and CLI."""
import binascii
import json
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import host_tool


class HostCodecTests(unittest.TestCase):
    def test_known_crc_udp_and_can_vectors(self):
        self.assertEqual(binascii.crc_hqx(b"123456789", 0xffff), 0x29b1)
        payload = bytes.fromhex("00 7f 80 ff")
        self.assertEqual(
            host_tool.udp_encode(0x1234, 1, payload).hex(),
            "0101123400000100045b0c007f80ff",
        )
        frames = host_tool.can_encode(0x1234, 1, payload, token=0xa5, base=0x400)
        self.assertEqual(len(frames), 3)
        self.assertEqual(frames[0]["id"], "0x400")
        self.assertEqual(frames[0]["data"], "01 01 12 34 00 04 03 A5")
        self.assertEqual(frames[1]["data"], "3B EF A5 00 00 00 00 00")
        self.assertEqual(frames[2]["data"], "00 7F 80 FF 00 00 00 00")
        self.assertEqual(host_tool.can_decode(frames), (0x1234, 1, payload))

    def test_boundary_lengths_round_trip(self):
        for size in (0, 1, 8, 9, 1024):
            payload = bytes(i & 255 for i in range(size))
            for base in (0x400, 0x500):
                with self.subTest(size=size, base=base):
                    frames = host_tool.can_encode(0x2345, 0, payload, token=0x7e, base=base)
                    self.assertEqual(host_tool.can_decode(frames), (0x2345, 0, payload))
            wire = host_tool.udp_encode(0x2345, 1, payload)
            self.assertEqual(host_tool.udp_decode(wire), (0x2345, 1, payload))

    def test_invalid_inputs_rejected(self):
        with self.assertRaises(ValueError):
            host_tool.validate(0x10000, 0, b"")
        with self.assertRaises(ValueError):
            host_tool.validate(0x0100, 2, b"")
        with self.assertRaises(ValueError):
            host_tool.validate(0x0100, 0, b"\x00" * 1025)
        with self.assertRaises(ValueError):
            host_tool.validate(0x0001, 0, b"\x00" * 8)
        with self.assertRaises(ValueError):
            host_tool.can_encode(0x1234, 0, b"", token=256)
        with self.assertRaises(ValueError):
            host_tool.can_encode(0x1234, 0, b"", token=-1)
        with self.assertRaises(ValueError):
            host_tool.can_encode(0x1234, 0, b"", base=0x300)

    def test_udp_decode_rejects_malformed_frames(self):
        wire = host_tool.udp_encode(0x1234, 1, b"\x01\x02")
        for label, bad in (
            ("truncated", wire[:10]),
            ("version", b"\x02" + wire[1:]),
            ("sequence", wire[:4] + b"\x00\x01" + wire[6:]),
            ("count", wire[:6] + b"\x02" + wire[7:]),
            ("length", wire + b"\x00"),
            ("crc", wire[:9] + bytes([wire[9] ^ 1]) + wire[10:]),
        ):
            with self.subTest(label=label), self.assertRaises(ValueError):
                host_tool.udp_decode(bad)

    def test_can_decode_rejects_malformed_frames(self):
        frames = host_tool.can_encode(0x1234, 1, b"\x01\x02\x03", token=0x55, base=0x400)

        def clone():
            return [dict(frame) for frame in frames]

        with self.assertRaises(ValueError):
            host_tool.can_decode(frames[:1])
        bad_dlc = clone()
        bad_dlc[0]["dlc"] = 7
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_dlc)
        bad_id = clone()
        bad_id[1]["id"] = "0x402"
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_id)
        bad_token = clone()
        raw = bytearray.fromhex(bad_token[1]["data"])
        raw[2] ^= 1
        bad_token[1]["data"] = raw.hex(" ").upper()
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_token)
        bad_reserved = clone()
        raw = bytearray.fromhex(bad_reserved[1]["data"])
        raw[7] = 1
        bad_reserved[1]["data"] = raw.hex(" ").upper()
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_reserved)
        bad_pad = clone()
        raw = bytearray.fromhex(bad_pad[2]["data"])
        raw[7] = 1
        bad_pad[2]["data"] = raw.hex(" ").upper()
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_pad)
        bad_crc = clone()
        raw = bytearray.fromhex(bad_crc[1]["data"])
        raw[0] ^= 1
        bad_crc[1]["data"] = raw.hex(" ").upper()
        with self.assertRaises(ValueError):
            host_tool.can_decode(bad_crc)


class HostToolCliTests(unittest.TestCase):
    def run_cli(self, *args):
        return subprocess.run(
            [sys.executable, "-B", "-W", "error", str(HERE / "host_tool.py"), *args],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=False,
        )

    def test_selftest_and_can_round_trip_cli(self):
        result = self.run_cli("selftest")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Host codec selftest PASS", result.stdout)

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "vec.json"
            enc = self.run_cli(
                "can-encode", "--id", "0x1234", "--flags", "1",
                "--hex", "00 7F 80 FF", "--token", "165", "--output", str(path),
            )
            self.assertEqual(enc.returncode, 0, enc.stderr)
            dec = self.run_cli("can-decode", str(path))
            self.assertEqual(dec.returncode, 0, dec.stderr)
            self.assertEqual(
                json.loads(dec.stdout),
                {
                    "message_id": "0x1234",
                    "flags": 1,
                    "length": 4,
                    "payload_hex": "00 7F 80 FF",
                },
            )
            missing = Path(tmp) / "bad.json"
            missing.write_text("{}", encoding="utf-8")
            bad = self.run_cli("can-decode", str(missing))
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn("frames", bad.stderr)

    def test_udp_loopback_wire_exchange(self):
        payload = b"\x00\x7f\x80\xff"
        wire = host_tool.udp_encode(0x1234, 1, payload)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver, \
                socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
            receiver.bind(("127.0.0.1", 0))
            receiver.settimeout(2.0)
            port = receiver.getsockname()[1]
            sender.sendto(wire, ("127.0.0.1", port))
            received, _ = receiver.recvfrom(2048)
        self.assertEqual(host_tool.udp_decode(received), (0x1234, 1, payload))


if __name__ == "__main__":
    unittest.main()
