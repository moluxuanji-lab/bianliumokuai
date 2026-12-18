# SPDX-License-Identifier: Apache-2.0
"""Offline M4 RS485 ADU vectors and independent codec checks; no serial I/O."""
import argparse
import binascii
import copy
import json
from pathlib import Path
import struct
import sys


CHUNK_SIZE = 240
MAX_PAYLOAD = 1024
MAX_ADU = 256
FUNCTION = 0x64
PREFIX = struct.Struct(">BBHHBH")
HEADER = struct.Struct(">BBHHBHH")


def crc_modbus(data):
    """CRC-16/MODBUS, reflected 0xA001, seed FFFF, no final xor."""
    crc = 0xffff
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xa001 if crc & 1 else crc >> 1
    return crc


def validate(message_id, flags, payload):
    if not 0 <= message_id <= 0xffff or flags not in (0, 1) or len(payload) > MAX_PAYLOAD:
        raise ValueError("Invalid message ID, flags or payload length")
    if message_id == 1 and len(payload) != 9:
        raise ValueError("Time ID 0001 requires 9 payload bytes")


def integer(value):
    return int(value, 0) if isinstance(value, str) else int(value)


def fragment_count(length):
    if not 0 <= length <= MAX_PAYLOAD:
        raise ValueError("Payload length must be 0..1024")
    return max(1, (length + CHUNK_SIZE - 1) // CHUNK_SIZE)


def encode(message_id, flags, payload, address=2, token=0):
    """Return JSON-ready complete ADUs, including destination and both CRCs."""
    payload = bytes(payload)
    validate(message_id, flags, payload)
    if not 1 <= address <= 247 or not 0 <= token <= 255:
        raise ValueError("Destination must be 1..247 and token must be 0..255")
    count = fragment_count(len(payload))
    normalized = PREFIX.pack(1, flags, message_id, 0, count, len(payload))
    logical_crc = binascii.crc_hqx(normalized + payload, 0xffff)
    adus = []
    for sequence in range(count):
        header = HEADER.pack(1, flags, message_id, sequence, count, len(payload), logical_crc)
        body = bytes((address, FUNCTION, token)) + header
        body += payload[sequence * CHUNK_SIZE:(sequence + 1) * CHUNK_SIZE]
        adu = body + crc_modbus(body).to_bytes(2, "little")
        adus.append({"address": address, "length": len(adu), "data": adu.hex(" ").upper()})
    return adus


def decode(document, address=None):
    """Decode exactly one ordered message; arrival timing cannot be checked offline."""
    adus = document.get("adus") if isinstance(document, dict) else document
    if not isinstance(adus, list) or not 1 <= len(adus) <= 5:
        raise ValueError("Expected an adus array containing 1..5 complete frames")
    if address is not None and not 1 <= address <= 247:
        raise ValueError("Expected destination must be 1..247")
    metadata = None
    chunks = []
    for index, record in enumerate(adus):
        if not isinstance(record, dict) or not isinstance(record.get("data"), str):
            raise ValueError("Each ADU must contain a hexadecimal data string")
        adu = bytes.fromhex(record["data"])
        if not 16 <= len(adu) <= MAX_ADU:
            raise ValueError("Truncated or oversized ADU")
        destination, function, token = adu[:3]
        if not 1 <= destination <= 247 or function != FUNCTION:
            raise ValueError("Invalid destination or function (expected 0x64)")
        if address is not None and destination != address:
            raise ValueError("Unexpected destination")
        if "address" in record and integer(record["address"]) != destination:
            raise ValueError("JSON destination differs from ADU bytes")
        if "length" in record and integer(record["length"]) != len(adu):
            raise ValueError("JSON length differs from ADU bytes")
        if crc_modbus(adu[:-2]) != int.from_bytes(adu[-2:], "little"):
            raise ValueError("ADU Modbus CRC mismatch")
        version, flags, message_id, sequence, count, length, logical_crc = HEADER.unpack(adu[3:14])
        if version != 1 or flags not in (0, 1) or length > MAX_PAYLOAD:
            raise ValueError("Invalid unified message header")
        if count != fragment_count(length) or sequence != index or len(adus) != count:
            raise ValueError("Missing, duplicate, out-of-order or invalid fragment count")
        expected_length = 16 + min(CHUNK_SIZE, length - sequence * CHUNK_SIZE)
        if len(adu) != expected_length:
            raise ValueError("ADU payload length does not match fragment position")
        current = (destination, token, version, flags, message_id, count, length, logical_crc)
        if metadata is None:
            metadata = current
        elif current != metadata:
            raise ValueError("Fragment destination, token or repeated header mismatch")
        chunks.append(adu[14:-2])
    destination, token, version, flags, message_id, count, length, logical_crc = metadata
    payload = b"".join(chunks)
    validate(message_id, flags, payload)
    normalized = PREFIX.pack(version, flags, message_id, 0, count, length)
    if binascii.crc_hqx(normalized + payload, 0xffff) != logical_crc:
        raise ValueError("Logical CCITT-FALSE CRC mismatch")
    return {"message_id": f"0x{message_id:04X}", "flags": flags, "length": length,
            "payload_hex": payload.hex(" ").upper(), "address": destination,
            "token": token, "adu_count": count}


def packet(message_id, flags, payload, address=2, token=0):
    adus = encode(message_id, flags, payload, address, token)
    return {"transport": "M4-RS485-RTU-envelope-v1", "hardware_tested": False,
            "rtu_timing_validated": False, "message": decode(adus, address), "adus": adus}


def write_json(path, value):
    text = json.dumps(value, indent=2) + "\n"
    if path is None:
        print(text, end="")
    else:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")


def mutate(adus, frame, offset, value):
    """Selftest helper: alter one byte while maintaining a valid outer CRC."""
    changed = copy.deepcopy(adus)
    wire = bytearray.fromhex(changed[frame]["data"])
    wire[offset] = value
    wire[-2:] = crc_modbus(wire[:-2]).to_bytes(2, "little")
    changed[frame]["data"] = wire.hex(" ").upper()
    return changed


def expect_rejected(label, adus):
    try:
        decode(adus)
    except ValueError:
        return
    raise AssertionError(f"Invalid case was accepted: {label}")


def selftest():
    # External known CRC vectors and the existing complete-message golden header.
    assert crc_modbus(b"123456789") == 0x4b37
    assert crc_modbus(bytes.fromhex("01 03 00 00 00 0A")) == 0xcdc5
    assert binascii.crc_hqx(b"123456789", 0xffff) == 0x29b1
    golden = encode(0x1234, 1, bytes.fromhex("00 7F 80 FF"), 2, 0xa5)
    assert golden[0]["data"] == "02 64 A5 01 01 12 34 00 00 01 00 04 5B 0C 00 7F 80 FF 0D 16"
    lengths = (0, 1, 239, 240, 241, 480, 481, 960, 961, 1024)
    for length in lengths:
        payload = bytes(i & 255 for i in range(length))
        for address, token in ((1, 0), (2, 0xa5), (247, 255)):
            adus = encode(0x1234, 1, payload, address, token)
            result = decode(adus, address)
            assert bytes.fromhex(result["payload_hex"]) == payload
            assert result["message_id"] == "0x1234" and result["flags"] == 1
            assert result["address"] == address and result["token"] == token
            assert result["adu_count"] == fragment_count(length)
            assert all(frame["length"] <= 256 for frame in adus)
    adus = encode(0x1234, 1, bytes(i & 255 for i in range(1024)), 2, 0xa5)
    assert [frame["length"] for frame in adus] == [256, 256, 256, 256, 80]
    for offset, value, label in ((0, 0, "broadcast"), (1, 0x63, "function"),
                                (3, 2, "version"), (4, 2, "flags"),
                                (7, 1, "sequence"), (9, 4, "count"),
                                (10, 5, "oversized logical payload")):
        expect_rejected(label, mutate(adus, 0, offset, value))
    for offset, value, label in ((0, 1, "destination"), (2, 0xa4, "token"),
                                (5, 0x13, "ID"), (12, 0xff, "logical CRC metadata")):
        altered = mutate(adus, 1, offset, value)
        if offset == 0:
            altered[1]["address"] = value
        expect_rejected(label, altered)
    expect_rejected("inner CRC", mutate(golden, 0, 14, 1))
    outer_bad = copy.deepcopy(golden)
    wire = bytearray.fromhex(outer_bad[0]["data"])
    wire[-1] ^= 1
    outer_bad[0]["data"] = wire.hex(" ")
    expect_rejected("outer CRC", outer_bad)
    expect_rejected("missing frame", adus[:-1])
    expect_rejected("duplicate frame", [adus[0], adus[0], *adus[2:]])
    expect_rejected("reordered frame", [adus[1], adus[0], *adus[2:]])
    expect_rejected("empty input", [])
    short = copy.deepcopy(golden)
    short[0]["data"] = "02 64 A5"
    expect_rejected("truncation", short)
    long = copy.deepcopy(adus)
    long[0]["data"] += " 00"
    expect_rejected("oversized ADU", long)
    bad_length = copy.deepcopy(golden)
    bad_length[0]["length"] -= 1
    expect_rejected("JSON length", bad_length)
    print("RS485 offline codec selftest PASS: CRC/golden vectors, 10 payload boundaries, invalid fragments")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("selftest", help="Offline checks only; no UART or real-time validation")
    p = sub.add_parser("encode", help="Generate complete ADU bytes, destination defaults to board 2")
    p.add_argument("--id", type=lambda value: int(value, 0), default=0x1234)
    p.add_argument("--flags", type=int, choices=(0, 1), default=0)
    payload = p.add_mutually_exclusive_group()
    payload.add_argument("--hex", default="", help="Hexadecimal payload bytes")
    payload.add_argument("--length", type=int, choices=range(1025), metavar="0..1024")
    p.add_argument("--token", type=int, choices=range(256), default=0)
    p.add_argument("--address", type=int, choices=range(1, 248), default=2, metavar="1..247")
    p.add_argument("--output", type=Path, help="JSON output path; default stdout")
    p = sub.add_parser("decode", help="Validate exactly one complete ordered message")
    p.add_argument("input", type=Path)
    p.add_argument("--address", type=int, choices=range(1, 248), metavar="1..247")
    p.add_argument("--output", type=Path)
    p = sub.add_parser("vectors", help="Create 0/1/1024-byte input vectors, never transmit")
    p.add_argument("--output", type=Path, required=True, help="Vector directory")
    args = parser.parse_args()
    if args.command == "selftest":
        selftest()
    elif args.command == "encode":
        data = (bytes(i & 255 for i in range(args.length)) if args.length is not None
                else bytes.fromhex(args.hex))
        write_json(args.output, packet(args.id, args.flags, data, args.address, args.token))
    elif args.command == "decode":
        document = json.loads(args.input.read_text(encoding="utf-8-sig"))
        write_json(args.output, decode(document, args.address))
    else:
        manifest = []
        for length in (0, 1, 1024):
            value = packet(0x1234, 1, bytes(i & 255 for i in range(length)), 2, 0xa5)
            path = args.output / f"rs485-{length}.json"
            write_json(path, value)
            manifest.append({"file": path.name, "payload_length": length,
                             "adu_lengths": [frame["length"] for frame in value["adus"]]})
        write_json(args.output / "rs485-vectors.json",
                   {"hardware_tested": False, "rtu_timing_validated": False, "vectors": manifest})


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, TypeError, KeyError, struct.error) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
