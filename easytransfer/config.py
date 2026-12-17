"""Константы протокола и настройки экземпляра."""

from dataclasses import dataclass, field
from pathlib import Path

APP_NAME = "EasyTransfer"
PROTO = "easytransfer/2"            # меняется при несовместимых изменениях протокола

CHUNK = 256 * 1024                  # размер блока данных
MAX_HEADER = 64 * 1024 * 1024       # предел заголовка (список файлов)

ANNOUNCE_INTERVAL = 2.0             # как часто объявлять себя в сети, сек
PEER_TIMEOUT = 7.0                  # через сколько секунд тишины устройство пропадает
CONFIRM_TIMEOUT = 120               # сколько ждём, пока получатель нажмёт «Да»
IO_TIMEOUT = 30                     # тишина в соединении дольше этого = обрыв
HEARTBEAT = 5                       # во время паузы отправитель шлёт «я жив»
RECONNECT_DELAY = 3                 # пауза между попытками переподключения
RECONNECT_WINDOW = 600              # отправитель пытается переподключиться до 10 минут
SESSION_TTL = 1800                  # получатель хранит недокачанное 30 минут
FINISHED_TTL = 600                  # сколько помнить завершённые входящие (для повторов)


def default_save_dir() -> Path:
    return Path.home() / "Downloads" / APP_NAME


@dataclass
class Settings:
    transfer_port: int = 47801
    discovery_port: int = 47800
    save_dir: Path = field(default_factory=default_save_dir)
    discovery: bool = True
    chunk_delay: float = 0.0        # искусственное замедление отправки — только для тестов
