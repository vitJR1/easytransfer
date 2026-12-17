"""Отправка файлов с паузой, отменой и переподключением с докачкой."""

import json
import select
import socket
import threading
import time
import uuid
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Optional

from ..config import (CHUNK, CONFIRM_TIMEOUT, HEARTBEAT, IO_TIMEOUT, PROTO,
                      RECONNECT_DELAY, RECONNECT_WINDOW, Settings)
from ..net.discovery import Peer
from ..net.protocol import Frame, recv_frame, recv_json, send_frame, send_json
from ..utils.format import files_word, human_size, objects_word
from .errors import FatalTransferError, TransferCancelled
from .models import OutgoingTransfer, State, Transfer
from .paths import SourceSet, collect


@dataclass
class _Link:
    """Состояние одного TCP-соединения: что прислал получатель."""
    acked: threading.Event = field(default_factory=threading.Event)
    remote_cancel: bool = False
    remote_error: Optional[str] = None
    dead: bool = False


class Sender:
    def __init__(self, settings: Settings, name: str,
                 on_new: Callable[[Transfer], None],
                 resolve_peer: Callable[[str], Optional[Peer]]):
        self.settings = settings
        self.name = name
        self.on_new = on_new
        self.resolve_peer = resolve_peer    # актуальный адрес устройства (IP мог смениться)

    def send(self, peer: Peer, paths) -> OutgoingTransfer:
        paths = [Path(p) for p in paths]
        title = (paths[0].name or str(paths[0])) if len(paths) == 1 else objects_word(len(paths))
        t = OutgoingTransfer(uuid.uuid4().hex, peer.name, title)
        t.is_folder = any(p.is_dir() for p in paths)
        self.on_new(t)
        threading.Thread(target=self._run, args=(t, peer, paths), daemon=True,
                         name=f"send-{t.id[:8]}").start()
        return t

    # --- жизненный цикл передачи ---

    def _run(self, t: OutgoingTransfer, peer: Peer, paths: list[Path]) -> None:
        t.message = "Подсчёт файлов…"
        try:
            source = collect(paths)
        except OSError as e:
            return t.finish(State.ERROR, f"Не удалось прочитать: {e}")
        if not source.files and not source.dirs:
            return t.finish(State.ERROR, "Нечего отправлять")
        t.total, t.count = source.total, len(source.files)
        header = {"proto": PROTO, "id": t.id, "sender": self.name,
                  "files": [{"path": f.rel, "size": f.size} for f in source.files],
                  "dirs": source.dirs}
        ip, port = peer.ip, peer.port

        while True:
            if t.cancelled:
                return t.finish(State.CANCELLED, "Передача отменена")
            try:
                self._session(t, ip, port, header, source)
                msg = f"Отправлено: {files_word(t.count)}, {human_size(t.total)}"
                if source.skipped:
                    msg += f" (пропущено недоступных: {source.skipped})"
                return t.finish(State.DONE, msg)
            except TransferCancelled as e:
                return t.finish(State.CANCELLED, str(e))
            except FatalTransferError as e:
                return t.finish(State.ERROR, str(e))
            except Exception as e:  # обрыв связи и прочие сетевые ошибки
                if t.cancelled:
                    continue
                if not t.connected_once:
                    if t.state == State.WAITING:
                        return t.finish(State.ERROR, "Получатель не ответил")
                    return t.finish(State.ERROR, f"Не удалось подключиться: {e}")
                now = time.monotonic()
                if t.retry_until is None:
                    t.retry_until = now + RECONNECT_WINDOW
                if now > t.retry_until:
                    return t.finish(State.ERROR, "Связь не восстановилась за 10 минут")
                t.state = State.RECONNECTING
                t.message = "Связь потеряна — переподключаюсь…"
                fresh = self.resolve_peer(peer.id)
                if fresh:
                    ip, port = fresh.ip, fresh.port
                t.wake.clear()
                if not t.cancelled:
                    t.wake.wait(RECONNECT_DELAY)

    def _session(self, t: OutgoingTransfer, ip: str, port: int, header: dict, source: SourceSet) -> None:
        """Одно соединение: рукопожатие, отправка недостающего, ожидание подтверждения."""
        sock = socket.create_connection((ip, port), timeout=5)
        link = _Link()
        try:
            sock.settimeout(IO_TIMEOUT)
            send_json(sock, header)
            t.sock = sock
            if not t.connected_once:
                t.state = State.WAITING
                t.message = f"Ждём подтверждения на «{t.peer}»…"
            offsets, done = self._handshake(t, self._await_response(t, sock), len(source.files))
            if offsets is None:
                return  # получатель уже всё получил раньше
            t.done_bytes = sum(min(o, f.size) for o, f in zip(offsets, source.files))
            t.reset_speed()
            t.state, t.message = State.ACTIVE, ""

            sock.settimeout(IO_TIMEOUT)
            threading.Thread(target=self._read_replies, args=(t, sock, link), daemon=True).start()
            if t.paused:
                t.send_control(Frame.PAUSE)

            for i, f in enumerate(source.files):
                if not done[i]:
                    self._send_file(t, sock, link, i, f, offsets[i])

            self._check(t, link)
            with t.wlock:
                send_frame(sock, Frame.END)
            deadline = time.monotonic() + IO_TIMEOUT * 2
            while not link.acked.wait(0.3):
                self._check(t, link)
                if time.monotonic() > deadline:
                    raise ConnectionError("нет подтверждения получения")
        finally:
            t.sock = None
            try:
                sock.close()
            except OSError:
                pass

    @staticmethod
    def _await_response(t: Transfer, sock) -> dict:
        """Ждать ответ получателя (он может думать до CONFIRM_TIMEOUT), не мешая отмене."""
        deadline = time.monotonic() + CONFIRM_TIMEOUT + 10
        while True:
            if t.cancelled:
                raise TransferCancelled("Передача отменена")
            readable, _, _ = select.select([sock], [], [], 0.3)
            if readable:
                return recv_json(sock)
            if time.monotonic() > deadline:
                raise TimeoutError("получатель не ответил")

    @staticmethod
    def _handshake(t: OutgoingTransfer, resp: dict, n_files: int):
        if resp.get("complete"):
            return None, None
        if not resp.get("ok"):
            if resp.get("cancelled"):
                raise TransferCancelled("Получатель отменил передачу")
            if resp.get("retry"):
                raise ConnectionError(resp.get("reason"))
            reason = resp.get("reason") or "получатель отклонил передачу"
            raise FatalTransferError(reason[:1].upper() + reason[1:])
        offsets, done = resp.get("offsets"), resp.get("done")
        if not isinstance(offsets, list) or not isinstance(done, list) \
                or len(offsets) != n_files or len(done) != n_files:
            raise FatalTransferError("Несовместимый ответ получателя")
        t.connected_once = True
        t.retry_until = None
        if resp.get("paused"):
            t.paused = True
        return [int(o) for o in offsets], [bool(d) for d in done]

    def _send_file(self, t, sock, link: _Link, index: int, f, offset: int) -> None:
        self._check(t, link)
        with t.wlock:
            send_frame(sock, Frame.FILE, json.dumps({"i": index, "offset": offset}).encode())
        try:
            fh = open(f.path, "rb")
            fh.seek(offset)
        except OSError as e:
            raise FatalTransferError(f"Не удалось открыть {f.rel}: {e}")
        with fh:
            left = f.size - offset
            while left > 0:
                self._check(t, link)
                if t.paused:
                    self._idle_while_paused(t, sock)
                    continue
                try:
                    chunk = fh.read(min(CHUNK, left))
                except OSError as e:
                    raise FatalTransferError(f"Ошибка чтения {f.rel}: {e}")
                if not chunk:
                    raise FatalTransferError(f"Файл {f.rel} изменился во время отправки")
                with t.wlock:
                    send_frame(sock, Frame.DATA, chunk)
                left -= len(chunk)
                t.add(len(chunk))
                if self.settings.chunk_delay:
                    time.sleep(self.settings.chunk_delay)

    @staticmethod
    def _idle_while_paused(t: Transfer, sock) -> None:
        t.wake.clear()
        if t.paused and not t.cancelled:
            t.wake.wait(HEARTBEAT)
        if t.paused:
            with t.wlock:
                send_frame(sock, Frame.HEARTBEAT)

    @staticmethod
    def _check(t: Transfer, link: _Link) -> None:
        if t.cancelled:
            raise TransferCancelled("Передача отменена")
        if link.remote_cancel:
            raise TransferCancelled("Получатель отменил передачу")
        if link.remote_error:
            raise FatalTransferError(f"Ошибка у получателя: {link.remote_error}")
        if link.dead:
            raise ConnectionError("связь прервана")

    @staticmethod
    def _read_replies(t: Transfer, sock, link: _Link) -> None:
        """Отдельный поток: команды от получателя (пауза, отмена, подтверждение)."""
        try:
            while True:
                kind, payload = recv_frame(sock, idle_ok=True)
                if kind == Frame.PAUSE:
                    t.paused = True
                elif kind == Frame.RESUME:
                    t.paused = False
                    t.wake.set()
                elif kind == Frame.CANCEL:
                    link.remote_cancel = True
                    t.wake.set()
                    return
                elif kind == Frame.ERROR:
                    link.remote_error = payload.decode("utf-8", "replace") or "неизвестная ошибка"
                    t.wake.set()
                    return
                elif kind == Frame.ACK:
                    link.acked.set()
                    return
        except Exception:
            link.dead = True
            t.wake.set()
