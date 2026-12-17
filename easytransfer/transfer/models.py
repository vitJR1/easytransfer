"""Модель передачи. Интерфейс только читает эти объекты и вызывает pause/resume/cancel."""

import threading
import time
from collections import deque
from dataclasses import dataclass
from enum import Enum
from pathlib import Path
from typing import Callable, Optional

from ..net.protocol import Frame, send_frame


class Direction(str, Enum):
    OUT = "out"
    IN = "in"


class State(str, Enum):
    PREPARING = "preparing"         # отправитель считает файлы
    WAITING = "waiting"             # ждём подтверждения получателя
    ACTIVE = "active"               # идёт передача (или пауза — см. Transfer.paused)
    RECONNECTING = "reconnecting"   # отправитель: связь потеряна, переподключаемся
    INTERRUPTED = "interrupted"     # получатель: связь потеряна, ждём отправителя
    DONE = "done"
    ERROR = "error"
    CANCELLED = "cancelled"


class Transfer:
    """Общее для входящей и исходящей передачи: прогресс, состояние, управление."""

    direction: Direction

    def __init__(self, tid: str, peer: str, title: str):
        self.id = tid
        self.peer = peer
        self.title = title
        self.total = 0
        self.count = 0
        self.is_folder = False
        self.done_bytes = 0
        self.state = State.PREPARING
        self.message = ""
        self.paused = False
        self.cancelled = False
        self.finished = False
        self.finished_at = 0.0
        self.sock = None                    # текущее соединение, если есть
        self.wlock = threading.Lock()       # запись в сокет из разных потоков
        self.wake = threading.Event()       # будит поток передачи (продолжить/отмена)
        self.on_cancel: Optional[Callable[["Transfer"], None]] = None
        self._samples: deque = deque()

    # --- прогресс ---

    def add(self, n: int) -> None:
        self.done_bytes += n
        now = time.monotonic()
        self._samples.append((now, self.done_bytes))
        while self._samples and now - self._samples[0][0] > 3:
            self._samples.popleft()

    def reset_speed(self) -> None:
        self._samples.clear()

    def speed(self) -> float:
        """Байт/с за последние ~3 секунды."""
        if self.paused or self.state != State.ACTIVE or len(self._samples) < 2:
            return 0.0
        (t0, b0), (t1, b1) = self._samples[0], self._samples[-1]
        if time.monotonic() - t1 > 2:
            return 0.0
        return (b1 - b0) / max(t1 - t0, 1e-3)

    # --- управление (вызывается из интерфейса) ---

    def send_control(self, kind: Frame) -> None:
        sock = self.sock
        if sock is None:
            return
        try:
            with self.wlock:
                send_frame(sock, kind)
        except OSError:
            pass

    def pause(self) -> None:
        if not self.finished:
            self.paused = True
            self.send_control(Frame.PAUSE)

    def resume(self) -> None:
        if not self.finished:
            self.paused = False
            self.send_control(Frame.RESUME)
            self.wake.set()

    def cancel(self) -> None:
        if self.finished:
            return
        self.cancelled = True
        self.send_control(Frame.CANCEL)
        self.wake.set()
        if self.on_cancel:
            self.on_cancel(self)

    def finish(self, state: State, message: str = "") -> None:
        self.state = state
        self.message = message
        self.paused = False
        self.finished_at = time.monotonic()
        self.finished = True


class OutgoingTransfer(Transfer):
    direction = Direction.OUT

    def __init__(self, tid: str, peer: str, title: str):
        super().__init__(tid, peer, title)
        self.connected_once = False         # получатель хоть раз принял соединение
        self.retry_until: Optional[float] = None


@dataclass
class IncomingFile:
    target: Path        # итоговый путь
    part: Path          # куда пишем, пока не докачали
    size: int
    completed: bool = False


class IncomingTransfer(Transfer):
    direction = Direction.IN

    def __init__(self, tid: str, peer: str, title: str, files: list[IncomingFile],
                 created_dirs: list[Path], folder: Path):
        super().__init__(tid, peer, title)
        self.files = files
        self.created_dirs = created_dirs    # верхние папки, созданные под эту передачу
        self.folder = folder                # что открыть по кнопке «Открыть»
        self.total = sum(f.size for f in files)
        self.count = len(files)
        self.io_lock = threading.Lock()     # одно активное соединение на передачу
        self.interrupted_at = 0.0
