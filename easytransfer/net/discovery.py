"""Поиск устройств в локальной сети через UDP-broadcast."""

import json
import socket
import threading
import time
from dataclasses import dataclass
from typing import Callable

from ..config import ANNOUNCE_INTERVAL, PEER_TIMEOUT, PROTO, Settings
from .netinfo import broadcast_targets


@dataclass
class Peer:
    id: str
    name: str
    ip: str
    port: int
    receiving: bool
    seen: float = 0.0


class Discovery:
    """Раз в ANNOUNCE_INTERVAL объявляет себя и собирает объявления других."""

    def __init__(self, settings: Settings, device_id: str, name: str,
                 is_receiving: Callable[[], bool]):
        self.settings = settings
        self.device_id = device_id
        self.name = name
        self.is_receiving = is_receiving
        self._peers: dict[str, Peer] = {}
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._out = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._out.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        self._in = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._in.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)

    def start(self) -> None:
        self._in.bind(("", self.settings.discovery_port))
        threading.Thread(target=self._listen, daemon=True, name="discovery-listen").start()
        threading.Thread(target=self._announce_loop, daemon=True, name="discovery-announce").start()

    def stop(self) -> None:
        self._stop.set()
        for s in (self._in, self._out):
            try:
                s.close()
            except OSError:
                pass

    def announce(self) -> None:
        msg = json.dumps({"app": PROTO, "id": self.device_id, "name": self.name,
                          "port": self.settings.transfer_port,
                          "receiving": self.is_receiving()}).encode("utf-8")
        for target in broadcast_targets():
            try:
                self._out.sendto(msg, (target, self.settings.discovery_port))
            except OSError:
                pass

    def peers(self) -> dict[str, Peer]:
        now = time.monotonic()
        with self._lock:
            for pid in [p for p, v in self._peers.items() if now - v.seen > PEER_TIMEOUT]:
                del self._peers[pid]
            return dict(self._peers)

    def _announce_loop(self) -> None:
        while not self._stop.is_set():
            self.announce()
            self._stop.wait(ANNOUNCE_INTERVAL)

    def _listen(self) -> None:
        while not self._stop.is_set():
            try:
                data, addr = self._in.recvfrom(4096)
                msg = json.loads(data.decode("utf-8"))
                if not isinstance(msg, dict) or msg.get("app") != PROTO or msg.get("id") == self.device_id:
                    continue
                peer = Peer(id=str(msg["id"]), name=str(msg.get("name", "?"))[:100], ip=addr[0],
                            port=int(msg.get("port", self.settings.transfer_port)),
                            receiving=bool(msg.get("receiving")), seen=time.monotonic())
            except (OSError, ValueError, KeyError, TypeError):
                continue
            with self._lock:
                self._peers[peer.id] = peer
