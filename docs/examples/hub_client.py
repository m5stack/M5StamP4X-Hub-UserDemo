#!/usr/bin/env python3
"""Small client for the StamP4X Hub HTTP API."""

import argparse
import json
import socket
import urllib.request


def discover(timeout=2.0):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(timeout)
    sock.sendto(b"M5HUB?", ("255.255.255.255", 3232))
    try:
        data, address = sock.recvfrom(4096)
    except socket.timeout:
        return None
    print(address[0], data.decode())
    return address[0]


def call(base, method, params=None, token=""):
    body = json.dumps({"method": method, "params": params or {}}).encode()
    request = urllib.request.Request(base.rstrip("/") + "/api/v1/rpc", data=body, method="POST")
    request.add_header("Content-Type", "application/json")
    if token:
        request.add_header("Authorization", "Bearer " + token)
    with urllib.request.urlopen(request, timeout=5) as response:
        return json.load(response)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", help="device IP; omit to discover")
    parser.add_argument("--method", default="system.info")
    parser.add_argument("--params", default="{}")
    parser.add_argument("--token", default="")
    args = parser.parse_args()
    host = args.host or discover()
    if not host:
        raise SystemExit("no hub answered M5HUB?")
    print(json.dumps(call(f"http://{host}", args.method, json.loads(args.params), args.token), indent=2))


if __name__ == "__main__":
    main()
