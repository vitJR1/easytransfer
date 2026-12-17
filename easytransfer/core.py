"""Фасад приложения: связывает поиск устройств, отправку и приём.

Интерфейс работает только с этим классом и с объектами Transfer.
"""

import socket
import uuid
from typing import Callable, Optional

from .config import Settings
from .net.discovery import Discovery, Peer
from .transfer.models import Transfer
from .transfer.receiver import AskFn, Receiver
from .transfer.sender import Sender


class TransferService:
    def __init__(self, settings: Optional[Settings] = None, *,
                 ask: AskFn, on_new: Callable[[Transfer], None]):
        """
        ask(sender, plan) -> bool — вызывается из фонового потока, может блокироваться.
        on_new(transfer)         — появилась новая передача (из любого потока).
        """
        self.settings = settings or Settings()
        self.device_id = uuid.uuid4().hex
        self.name = socket.gethostname()
        self.receiver = Receiver(self.settings, ask, on_new)
        self.sender = Sender(self.settings, self.name, on_new, self._resolve_peer)
        self.discovery = (Discovery(self.settings, self.device_id, self.name, lambda: self.receiving)
                          if self.settings.discovery else None)

    def start(self) -> None:
        """Может бросить OSError, если порт занят (программа уже запущена)."""
        self.receiver.start()
        if self.discovery:
            self.discovery.start()

    def close(self) -> None:
        self.receiver.stop()
        if self.discovery:
            self.discovery.stop()

    @property
    def save_dir(self):
        return self.settings.save_dir

    @property
    def receiving(self) -> bool:
        return self.receiver.receiving

    @receiving.setter
    def receiving(self, on: bool) -> None:
        self.receiver.receiving = on
        if self.discovery:
            self.discovery.announce()   # сразу сообщить другим

    def peers(self) -> dict[str, Peer]:
        return self.discovery.peers() if self.discovery else {}

    def send(self, peer: Peer, paths) -> Transfer:
        return self.sender.send(peer, paths)

    def _resolve_peer(self, peer_id: str) -> Optional[Peer]:
        return self.peers().get(peer_id)
