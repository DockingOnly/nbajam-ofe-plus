"""Phase 0 of online play: listens where the game looks for EA's servers and logs what it sends.

Never answers, so the game times out after its first packet; that packet is what we want:
whether the connection starts with SSL/TLS (16 03 xx) or a plain Blaze header, and which
component and command come first.

    python server/probe.py [port ...]          (default: 42124 42127 80 443 10041)

Run the game with  --online=true --online_tunnel=false --online_server=127.0.0.1
"""

import asyncio
import sys
import time

DEFAULT_PORTS = [42124, 42127, 80, 443, 10041]
RECORDS = {0x14: "change cipher spec", 0x15: "alert", 0x16: "handshake", 0x17: "application data"}


def describe(data: bytes) -> str:
    if len(data) >= 3 and data[1] == 3 and data[0] in RECORDS:
        text = f"SSL/TLS {RECORDS[data[0]]} record, version 3.{data[2]}"
        # ClientHello: record header (5), handshake type 1, u24 length, u16 version.
        if data[0] == 0x16 and len(data) >= 11 and data[5] == 1:
            text += f", ClientHello for version {data[9]}.{data[10]}"
        return text
    if data[:4] in (b"GET ", b"POST", b"HTTP"):
        return "HTTP: " + data.split(b"\r\n", 1)[0].decode("latin-1")
    if len(data) >= 12:
        be = lambda i: int.from_bytes(data[i:i + 2], "big")
        return (f"as Blaze: length {be(0)} component {be(2):#x} command {be(4):#x} "
                f"error {be(6):#x} type {be(8):#x} id {be(10)}")
    return ""


def dump(data: bytes) -> str:
    lines = []
    for at in range(0, min(len(data), 512), 16):
        row = data[at:at + 16]
        text = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        lines.append(f"    {at:04x}  {row.hex(' '):<47}  {text}")
    if len(data) > 512:
        lines.append(f"    ... {len(data) - 512} more bytes")
    return "\n".join(lines)


def log(text: str) -> None:
    print(time.strftime("%H:%M:%S"), text, flush=True)


def handler(port: int):
    async def handle(reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        peer = "%s:%d" % writer.get_extra_info("peername")[:2]
        log(f"port {port}: connection from {peer}")
        try:
            while True:
                data = await asyncio.wait_for(reader.read(65536), timeout=60)
                if not data:
                    break
                log(f"port {port}: {len(data)} bytes from {peer}  {describe(data)}\n{dump(data)}")
        except (asyncio.TimeoutError, ConnectionError):
            pass
        log(f"port {port}: {peer} closed")
        writer.close()
    return handle


async def main(ports: list[int]) -> None:
    servers = []
    for port in ports:
        try:
            servers.append(await asyncio.start_server(handler(port), "0.0.0.0", port))
            log(f"listening on TCP {port}")
        except OSError as error:
            log(f"TCP {port}: {error}")
    await asyncio.gather(*(server.serve_forever() for server in servers))


if __name__ == "__main__":
    asyncio.run(main([int(p) for p in sys.argv[1:]] or DEFAULT_PORTS))
