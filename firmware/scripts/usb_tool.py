# SPDX-License-Identifier: Apache-2.0
"""USB stream vectors/selftest and an optional pyserial hardware bridge check."""
import argparse
import json
from pathlib import Path
import socket
import sys
import time

from host_tool import udp_encode, udp_decode, display


class Stream:
    """Independent PC stream decoder; no dependency on firmware parser."""
    def __init__(self):
        self.data = bytearray()
        self.started = None

    def feed(self, chunk, now=None):
        now = time.monotonic() if now is None else now
        if self.data and now - self.started >= 0.2:
            self.data.clear()
        if not self.data:
            self.started = now
        self.data.extend(chunk)
        messages = []
        while len(self.data) >= 11:
            b = self.data
            length = int.from_bytes(b[7:9], "big")
            if b[0] != 1 or b[1] & ~1 or b[4:7] != b'\x00\x00\x01' or length > 1024:
                del b[0]
                continue
            if len(b) < 11 + length:
                break
            try:
                message = udp_decode(bytes(b[:11 + length]))
            except ValueError:
                del b[0]
                continue
            messages.append(message)
            del b[:11 + length]
            if b:
                self.started = now
        return messages


def selftest():
    for length in (0, 1, 1024):
        payload = bytes(i & 255 for i in range(length))
        wire = udp_encode(0x1234, 1, payload)
        for split in range(len(wire) + 1):
            stream = Stream()
            found = stream.feed(wire[:split], 0) + stream.feed(wire[split:], 0.01)
            assert found == [udp_decode(wire)]
        assert len(Stream().feed(wire + wire, 0)) == 2
        assert Stream().feed(b'\xff' * 37 + wire, 0) == [udp_decode(wire)]
    stream = Stream()
    stream.feed(wire[:7], 0)
    assert stream.feed(wire, 0.2) == [udp_decode(wire)]
    print('PASS: USB PC stream split/coalesce/timeout vectors (no hardware)')


def bridge_check(args):
    try:
        import serial
    except ImportError as exc:
        raise RuntimeError('Hardware command needs pyserial: python -m pip install pyserial') from exc
    # DTR stays asserted for the entire run. Closing the port quarantines M2.
    with serial.Serial(args.port, 115200, timeout=0.02, write_timeout=1) as port, \
            socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        port.dtr = True
        udp.bind((args.local, 4242))
        udp.settimeout(2)
        time.sleep(0.3)
        for length in (0, 1, 1024):
            payload = bytes(i & 255 for i in range(length))
            wire = udp_encode(0x1234, 1, payload)
            expected = udp_decode(wire)
            # USB -> router -> Ethernet; arbitrary serial writes.
            for offset in range(0, len(wire), 61):
                block = wire[offset:offset + 61]
                if port.write(block) != len(block):
                    raise RuntimeError('Short serial write')
            received, peer = udp.recvfrom(2048)
            if peer != (args.board, 4242) or udp_decode(received) != expected:
                raise RuntimeError('USB -> Ethernet mismatch')
            # Ethernet -> router -> USB. Native CAN3 fanout may independently fail.
            udp.sendto(wire, (args.board, 4242))
            stream, found, deadline = Stream(), [], time.monotonic() + 2
            while not found and time.monotonic() < deadline:
                found.extend(stream.feed(port.read(2048)))
            if found != [expected]:
                raise RuntimeError('Ethernet -> USB mismatch or timeout')
            print(f'PASS: bidirectional USB/Ethernet, payload={length}')
        print('Hardware run complete; save this output and RTT counters. Reset MCU before next session.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    sub.add_parser('selftest')
    p = sub.add_parser('vectors')
    p.add_argument('--output', type=Path, required=True)
    p = sub.add_parser('bridge-check', help='ONLY after USB electrical/role verification')
    p.add_argument('--port', required=True, help='CDC COM port, e.g. COM7')
    p.add_argument('--local', default='192.0.2.2')
    p.add_argument('--board', default='192.0.2.1')
    args = parser.parse_args()
    if args.command == 'selftest':
        selftest()
    elif args.command == 'bridge-check':
        bridge_check(args)
    else:
        args.output.mkdir(parents=True, exist_ok=True)
        vectors = []
        for length in (0, 1, 1024):
            wire = udp_encode(0x1234, 1, bytes(i & 255 for i in range(length)))
            (args.output / f'usb-{length}.bin').write_bytes(wire)
            vectors.append({'payload_length': length, 'wire_length': len(wire),
                            'hex': wire.hex().upper(), 'message': display(udp_decode(wire))})
        (args.output / 'usb-vectors.json').write_text(json.dumps(vectors, indent=2) + '\n')


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, OSError, ValueError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        sys.exit(1)
