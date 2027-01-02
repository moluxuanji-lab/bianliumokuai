# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline CAN vectors and UDP hardware-test tools; uses only the Python standard library."""
import argparse
import binascii
import json
from pathlib import Path
import socket
import struct


def validate(message_id, flags, payload):
    if not 0 <= message_id <= 0xffff or flags not in (0, 1) or len(payload) > 1024:
        raise ValueError("Invalid ID, flags or payload length")
    if message_id == 1 and len(payload) != 9:
        raise ValueError("Time ID 0001 requires 9 payload bytes")


def prefix(message_id, flags, count, length):
    return struct.pack(">BBHHBH", 1, flags, message_id, 0, count, length)


def udp_encode(message_id, flags, payload):
    validate(message_id, flags, payload)
    header = prefix(message_id, flags, 1, len(payload))
    return header + struct.pack(">H", binascii.crc_hqx(header + payload, 0xffff)) + payload


def udp_decode(wire):
    if len(wire) < 11:
        raise ValueError("Truncated UDP frame")
    version, flags, message_id, sequence, count, length = struct.unpack(">BBHHBH", wire[:9])
    if version != 1 or sequence != 0 or count != 1 or len(wire) != 11 + length:
        raise ValueError("Invalid UDP header or length")
    payload = wire[11:]
    validate(message_id, flags, payload)
    if binascii.crc_hqx(wire[:9] + payload, 0xffff) != int.from_bytes(wire[9:11], "big"):
        raise ValueError("UDP CRC mismatch")
    return message_id, flags, payload


def can_encode(message_id, flags, payload, token=0, base=0x400):
    validate(message_id, flags, payload)
    if not 0 <= token <= 0xff:
        raise ValueError("CAN token must be in 0..255")
    if base not in (0x400, 0x500):
        raise ValueError("CAN base ID must be 0x400 or 0x500")
    count = 2 + (len(payload) + 7) // 8
    crc = binascii.crc_hqx(prefix(message_id, flags, count, len(payload)) + payload, 0xffff)
    pieces = [struct.pack(">BBHHBB", 1, flags, message_id, len(payload), count, token),
              struct.pack(">HB5x", crc, token)]
    pieces.extend(payload[i:i + 8].ljust(8, b"\0") for i in range(0, len(payload), 8))
    return [{"id": f"0x{base + n:03X}", "dlc": 8, "data": data.hex(" ").upper()}
            for n, data in enumerate(pieces)]


def can_decode(frames):
    if not isinstance(frames, list) or len(frames) < 2:
        raise ValueError("Missing CAN headers")
    data = [bytes.fromhex(frame["data"]) for frame in frames]
    if any(frame["dlc"] != 8 or len(chunk) != 8 for frame, chunk in zip(frames, data)):
        raise ValueError("All CAN frames must have DLC 8")
    version, flags, message_id, length, count, token = struct.unpack(">BBHHBB", data[0])
    base = int(frames[0]["id"], 0)
    if base not in (0x400, 0x500) or any(int(f["id"], 0) != base + i for i, f in enumerate(frames)):
        raise ValueError("Missing, duplicate or out-of-order CAN ID")
    if version != 1 or count != 2 + (length + 7) // 8 or len(data) != count:
        raise ValueError("Invalid header or frame count")
    if data[1][2] != token or data[1][3:] != bytes(5):
        raise ValueError("Header token or reserved-byte mismatch")
    padded = b"".join(data[2:])
    if any(padded[length:]):
        raise ValueError("Non-zero CAN tail padding")
    payload = padded[:length]
    validate(message_id, flags, payload)
    expected_crc = binascii.crc_hqx(prefix(message_id, flags, count, length) + payload, 0xffff)
    if expected_crc != int.from_bytes(data[1][:2], "big"):
        raise ValueError("CAN CRC mismatch")
    return message_id, flags, payload


def display(message):
    message_id, flags, payload = message
    return {"message_id": f"0x{message_id:04X}", "flags": flags,
            "length": len(payload), "payload_hex": payload.hex(" ").upper()}


def selftest():
    assert binascii.crc_hqx(b"123456789", 0xffff) == 0x29b1
    payload = bytes.fromhex("00 7f 80 ff")
    assert udp_encode(0x1234, 1, payload).hex() == "0101123400000100045b0c007f80ff"
    frames = can_encode(0x1234, 1, payload, 0xa5)
    assert frames[0]["data"] == "01 01 12 34 00 04 03 A5"
    assert frames[1]["data"] == "3B EF A5 00 00 00 00 00"
    for size in (0, 1, 8, 9, 1024):
        payload = bytes(i & 255 for i in range(size))
        assert can_decode(can_encode(0x1234, 1, payload)) == (0x1234, 1, payload)
        assert udp_decode(udp_encode(0x1234, 1, payload)) == (0x1234, 1, payload)
    print("Host codec selftest PASS: independent CRC/UDP/CAN vectors and 5 lengths")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("selftest")
    for name in ("can-encode", "udp-send"):
        p = sub.add_parser(name)
        p.add_argument("--id", type=lambda text: int(text, 0), default=0x1234)
        p.add_argument("--flags", type=int, choices=(0, 1), default=0)
        group = p.add_mutually_exclusive_group()
        group.add_argument("--hex", default="")
        group.add_argument("--length", type=int, choices=range(1025), metavar="0..1024")
        if name == "can-encode":
            p.add_argument("--token", type=int, choices=range(256), default=0)
            p.add_argument("--base", type=lambda text: int(text, 0), choices=(0x400, 0x500), default=0x400)
            p.add_argument("--output", type=Path)
        else:
            p.add_argument("--local", default="192.0.2.2")
            p.add_argument("--board", default="192.0.2.1")
            p.add_argument("--port", type=int, default=4242)
    p = sub.add_parser("udp-recv")
    p.add_argument("--local", default="192.0.2.2")
    p.add_argument("--port", type=int, default=4242)
    p.add_argument("--timeout", type=float, default=30)
    p = sub.add_parser("can-decode")
    p.add_argument("input", type=Path)
    args = parser.parse_args()
    if args.command == "selftest":
        selftest()
        return
    if args.command == "can-decode":
        obj = json.loads(args.input.read_text(encoding="utf-8"))
        if not isinstance(obj, dict) or "frames" not in obj:
            raise ValueError("Input JSON must contain a 'frames' array")
        print(json.dumps(display(can_decode(obj["frames"])), indent=2))
        return
    if args.command == "udp-recv":
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind((args.local, args.port))
            sock.settimeout(args.timeout)
            wire, source = sock.recvfrom(65535)
            result = display(udp_decode(wire))
            result["source"] = list(source)
            print(json.dumps(result, indent=2))
        return
    payload = (bytes(i & 255 for i in range(args.length)) if args.length is not None
               else bytes.fromhex(args.hex))
    wire = udp_encode(args.id, args.flags, payload)
    if args.command == "can-encode":
        result = {"message": display((args.id, args.flags, payload)),
                  "frames": can_encode(args.id, args.flags, payload, args.token, args.base),
                  "equivalent_udp_hex": wire.hex(" ").upper()}
        text = json.dumps(result, indent=2) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8")
        else:
            print(text, end="")
    else:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.bind((args.local, args.port))
            sent = sock.sendto(wire, (args.board, args.port))
            print(f"Sent {sent} bytes from {args.local}:{args.port} to {args.board}:{args.port}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise SystemExit(str(error)) from None
