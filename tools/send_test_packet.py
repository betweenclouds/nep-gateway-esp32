#!/usr/bin/env python3
"""Send a NEP test packet to the gateway and print the time reply.

Mimics the inverter: POST /i.php with Host www.nepviewer.net and a 45-byte
binary body. Lets you test the gateway without a real inverter.

Examples:
    python3 tools/send_test_packet.py 192.168.1.50
    python3 tools/send_test_packet.py 192.168.1.50 --vector 2
    python3 tools/send_test_packet.py 192.168.1.50 --hex 7926...5f
    python3 tools/send_test_packet.py 192.168.1.50 --corrupt   # expect 400
"""
import argparse
import http.client
import sys

VECTORS = {
    1: "7926004014ffffffffffffffff1c00c3c3c3c3785634120000755752172010002bfe31cf145c1a0684bb2e395f",
    2: "7926004014ffffffffffffffff1c00c3c3c3c3785634120000443552183010001af8312f136a21068402026f5b",
    # BDM-600 (dual input): gateway id 00000f0f0f0f0000, 125.4 W, 2.2 A + 1.9 A
    3: "792600401400000f0f0f0f00001c00c3c3c3c37856341200007b26ea2200101613aa31700b8800058a02f037f3",
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("host", help="IP address or hostname of the gateway")
    parser.add_argument("--port", type=int, default=80)
    parser.add_argument("--vector", type=int, choices=sorted(VECTORS), default=1, help="built-in test vector (1, 2: BDM-400; 3: BDM-600)")
    parser.add_argument("--hex", help="send this hex string instead of a built-in vector")
    parser.add_argument("--corrupt", action="store_true", help="flip one payload bit to provoke a 400")
    parser.add_argument("--timeout", type=float, default=5.0)
    args = parser.parse_args()

    packet = bytearray.fromhex(args.hex if args.hex else VECTORS[args.vector])
    if args.corrupt:
        packet[25] ^= 0x01

    print(f"POST http://{args.host}:{args.port}/i.php ({len(packet)} bytes)")
    print(f"body: {packet.hex()}")

    conn = http.client.HTTPConnection(args.host, args.port, timeout=args.timeout)
    try:
        conn.request(
            "POST",
            "/i.php",
            body=bytes(packet),
            headers={
                "Host": "www.nepviewer.net",
                "Content-Type": "application/octet-stream",
                "Connection": "close",
            },
        )
        resp = conn.getresponse()
        body = resp.read()
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    finally:
        conn.close()

    print(f"status: {resp.status} {resp.reason}")
    for name, value in resp.getheaders():
        print(f"  {name}: {value}")
    text = body.decode("ascii", errors="replace")
    print(f"body: {text}")
    if resp.status == 200 and len(text) == 14 and text.isdigit():
        print(f"time: {text[0:4]}-{text[4:6]}-{text[6:8]} {text[8:10]}:{text[10:12]}:{text[12:14]}")
    return 0 if resp.status == 200 else 1


if __name__ == "__main__":
    sys.exit(main())
