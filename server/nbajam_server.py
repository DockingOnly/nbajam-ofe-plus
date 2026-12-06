"""NBA Jam OFE+ online server (POST_LAUNCH_ROADMAP.md, section 7). Work in progress.

Phase 1 so far: EA's redirector, which tells the game which Blaze server to use (this one),
and a Blaze listener that decodes and logs every request. Nothing is answered on the Blaze
port yet; the log shows what the game asks for, in order.

    python server/nbajam_server.py [--host ADDRESS] [--blaze-port 10041]

Run the game with  --online=true --online_tunnel=false --online_server=<this PC's address>.
The game reaches the redirector as an Xbox LIVE title server: our XNet layer
(src/nbajam_net.cpp) answers the title server lookup with --online_server, and the game
connects to its port 42124 in plain TCP (no SSL; on the Xbox, LIVE secured the link).
"""

from __future__ import annotations

import argparse
import asyncio
import ipaddress
import logging
import socket

from blaze import tdf
from blaze.tdf import i, s, struct, union

REDIRECTOR_PORT = 42124
BLAZE_PORT = 10041

COMPONENT_REDIRECTOR = 0x5
CMD_GET_SERVER_INSTANCE = 0x1
REPLY = 0x1000

COMPONENTS = {0x1: "authentication", 0x4: "game manager", 0x5: "redirector", 0x7: "stats",
              0x9: "util", 0xF: "messaging", 0x19: "association lists", 0x1C: "game reporting",
              0x7802: "user sessions"}

log = logging.getLogger("server")


def component_name(component: int) -> str:
    return COMPONENTS.get(component, f"component {component:#x}")


def server_instance_info(host: str, ip: int, port: int) -> bytes:
    """Redirector::ServerInstanceInfo, with an IpAddress (ServerAddress union member 0)."""
    return tdf.encode([
        union("ADDR", 0, struct("VALU", [s("HOST", host), i("IP", ip), i("PORT", port)])),
        i("SECU", 0),  # plain TCP
        i("XDNS", 0),
    ])


async def read_packets(reader: asyncio.StreamReader):
    buffer = b""
    while True:
        chunk = await reader.read(65536)
        if not chunk:
            return
        buffer += chunk
        while True:
            packet, buffer = tdf.decode_packet(buffer)
            if packet is None:
                break
            yield packet


def describe(packet: tdf.Packet) -> str:
    return (f"{component_name(packet.component)} command {packet.command:#x} "
            f"type {packet.type:#x} id {packet.id}")


class Server:
    def __init__(self, host: str, blaze_port: int):
        self.host = host
        self.ip = int(ipaddress.IPv4Address(socket.gethostbyname(host)))
        self.blaze_port = blaze_port

    async def redirector(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        peer = "%s:%d" % writer.get_extra_info("peername")[:2]
        log.info("redirector: %s connected", peer)
        try:
            async for packet in read_packets(reader):
                log.info("redirector <- %s\n%s", describe(packet), tdf.dump(packet.fields))
                if (packet.component, packet.command) == (COMPONENT_REDIRECTOR,
                                                          CMD_GET_SERVER_INSTANCE):
                    body = server_instance_info(self.host, self.ip, self.blaze_port)
                    writer.write(tdf.encode_packet(packet.component, packet.command, body,
                                                   type=REPLY, id=packet.id))
                    await writer.drain()
                    log.info("redirector -> Blaze server %s:%d", self.host, self.blaze_port)
        except ConnectionError:
            pass
        log.info("redirector: %s closed", peer)
        writer.close()

    async def blaze(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        peer = "%s:%d" % writer.get_extra_info("peername")[:2]
        log.info("blaze: %s connected", peer)
        try:
            async for packet in read_packets(reader):
                log.info("blaze <- %s\n%s", describe(packet), tdf.dump(packet.fields))
        except (ConnectionError, ValueError) as error:
            log.info("blaze: %s: %s", peer, error)
        log.info("blaze: %s closed", peer)
        writer.close()


async def main() -> None:
    parser = argparse.ArgumentParser(description="NBA Jam OFE+ online server")
    parser.add_argument("--host", default="127.0.0.1",
                        help="address the game should reach this server at")
    parser.add_argument("--blaze-port", type=int, default=BLAZE_PORT)
    args = parser.parse_args()
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s", datefmt="%H:%M:%S")
    server = Server(args.host, args.blaze_port)
    redirector = await asyncio.start_server(server.redirector, "0.0.0.0", REDIRECTOR_PORT)
    blaze = await asyncio.start_server(server.blaze, "0.0.0.0", args.blaze_port)
    log.info("redirector on TCP %d, Blaze on TCP %d, telling the game %s", REDIRECTOR_PORT,
             args.blaze_port, args.host)
    await asyncio.gather(redirector.serve_forever(), blaze.serve_forever())


if __name__ == "__main__":
    asyncio.run(main())
