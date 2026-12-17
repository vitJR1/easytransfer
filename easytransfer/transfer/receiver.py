"""Приём файлов: TCP-сервер, сессии с докачкой, безопасная запись на диск."""

import json
import os
import socket
import threading
import time
from typing import Callable

from ..config import CONFIRM_TIMEOUT, FINISHED_TTL, IO_TIMEOUT, PROTO, SESSION_TTL, Settings
from ..net.protocol import Frame, ProtocolError, recv_frame, recv_json, send_frame, send_json
from ..utils.format import files_word, human_size, objects_word
from .errors import StorageError, TransferCancelled
from .models import IncomingFile, IncomingTransfer, State, Transfer
from .paths import Plan, make_plan, unique_name

AskFn = Callable[[str, Plan], bool]     # (имя отправителя, план) -> принять?


class Receiver:
    def __init__(self, settings: Settings, ask: AskFn, on_new: Callable[[Transfer], None]):
        self.settings = settings
        self.ask = ask
        self.on_new = on_new
        self.receiving = False                          # принимать новые передачи
        self._sessions: dict[str, IncomingTransfer] = {}  # по id передачи
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._server = None

    @property
    def save_dir(self):
        return self.settings.save_dir

    def start(self) -> None:
        self._server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._server.bind(("", self.settings.transfer_port))
        self._server.listen(16)
        threading.Thread(target=self._accept_loop, daemon=True, name="recv-accept").start()
        threading.Thread(target=self._maintenance, daemon=True, name="recv-maintenance").start()

    def stop(self) -> None:
        self._stop.set()
        if self._server:
            try:
                self._server.close()
            except OSError:
                pass

    # --- сервер ---

    def _accept_loop(self) -> None:
        while not self._stop.is_set():
            try:
                conn, addr = self._server.accept()
            except OSError:
                return
            threading.Thread(target=self._handle, args=(conn, addr), daemon=True).start()

    def _maintenance(self) -> None:
        """Удаляет недокачанное, если отправитель долго не возвращается."""
        while not self._stop.wait(10):
            now = time.monotonic()
            with self._lock:
                items = list(self._sessions.items())
            for tid, t in items:
                if (t.state == State.INTERRUPTED and now - t.interrupted_at > SESSION_TTL
                        and t.io_lock.acquire(blocking=False)):
                    try:
                        if t.state == State.INTERRUPTED:
                            self._discard(t)
                            t.finish(State.ERROR, "Отправитель так и не переподключился — передача прервана")
                    finally:
                        t.io_lock.release()
                if t.finished and now - t.finished_at > FINISHED_TTL:
                    with self._lock:
                        self._sessions.pop(tid, None)

    @staticmethod
    def _reject(conn, reason: str, **extra) -> None:
        try:
            send_json(conn, {"ok": False, "reason": reason, **extra})
        except OSError:
            pass

    def _handle(self, conn, addr) -> None:
        try:
            conn.settimeout(IO_TIMEOUT)
            header = recv_json(conn)
            if not isinstance(header, dict) or header.get("proto") != PROTO:
                return self._reject(conn, "другая версия EasyTransfer — обновите программу на обоих компьютерах")
            tid = str(header.get("id", ""))
            with self._lock:
                t = self._sessions.get(tid)

            if t is None:                                   # новая передача
                t = self._accept_new(conn, addr, tid, header)
                if t is None:
                    return
            elif t.finished:                                # повтор после завершения
                if t.state == State.DONE:
                    return send_json(conn, {"ok": True, "complete": True})
                return self._reject(conn, "передача отменена", cancelled=t.state == State.CANCELLED)

            # переподключение: рвём старое соединение и ждём, пока его поток допишет файл
            old = t.sock
            if old is not None:
                try:
                    old.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
            if not t.io_lock.acquire(timeout=20):
                return self._reject(conn, "предыдущее соединение ещё не закрыто", retry=True)
            try:
                self._receive(t, conn)
            finally:
                t.io_lock.release()
        except Exception:
            pass
        finally:
            conn.close()

    def _accept_new(self, conn, addr, tid: str, header: dict):
        if not self.receiving:
            return self._reject(conn, "на компьютере получателя выключен приём")
        try:
            plan = make_plan(header)
        except (ValueError, KeyError, TypeError) as e:
            return self._reject(conn, f"некорректный список файлов: {e}")
        sender = str(header.get("sender") or addr[0])[:100]
        conn.settimeout(CONFIRM_TIMEOUT + 15)
        if not self.ask(sender, plan):
            return self._reject(conn, "получатель отклонил передачу")
        conn.settimeout(IO_TIMEOUT)
        try:
            return self._create_session(tid, sender, plan)
        except OSError as e:
            return self._reject(conn, f"получатель не может сохранить файлы: {e}")

    # --- сессия ---

    def _create_session(self, tid: str, sender: str, plan: Plan) -> IncomingTransfer:
        """Резервирует имена в папке приёма и создаёт передачу."""
        created_dirs, mapping = [], {}
        with self._lock:
            self.save_dir.mkdir(parents=True, exist_ok=True)
            try:
                for top, info in plan.tops.items():
                    is_dir = info.kind == "dir"
                    name = unique_name(self.save_dir, top, is_dir)
                    if is_dir:
                        (self.save_dir / name).mkdir()
                        created_dirs.append(self.save_dir / name)
                    else:  # занимаем имя сразу, чтобы параллельная передача его не взяла
                        (self.save_dir / (name + ".part")).touch()
                    mapping[top] = name
            except OSError:
                for d in created_dirs:
                    try:
                        d.rmdir()
                    except OSError:
                        pass
                for top, name in mapping.items():
                    if plan.tops[top].kind == "file":
                        (self.save_dir / (name + ".part")).unlink(missing_ok=True)
                raise

        files = []
        for pf in plan.files:
            target = self.save_dir.joinpath(mapping[pf.parts[0]], *pf.parts[1:])
            files.append(IncomingFile(target, target.with_name(target.name + ".part"), pf.size))
        for parts in plan.dirs:
            self.save_dir.joinpath(mapping[parts[0]], *parts[1:]).mkdir(parents=True, exist_ok=True)

        names = list(mapping.values())
        title = names[0] if len(names) == 1 else objects_word(len(names))
        folder = created_dirs[0] if len(names) == 1 and created_dirs else self.save_dir
        t = IncomingTransfer(tid, sender, title, files, created_dirs, folder)
        t.is_folder = plan.is_folder
        t.on_cancel = self._on_cancel
        with self._lock:
            self._sessions[tid] = t
        self.on_new(t)
        return t

    def _on_cancel(self, t: Transfer) -> None:
        # нет соединения (связь прервана) — убираем сразу; иначе это сделает поток приёма
        if t.io_lock.acquire(blocking=False):
            try:
                if not t.finished:
                    self._discard(t)
                    t.finish(State.CANCELLED, "Передача отменена")
            finally:
                t.io_lock.release()

    @staticmethod
    def _discard(t: IncomingTransfer) -> None:
        """Удалить недокачанное. Полностью полученные файлы остаются."""
        for f in t.files:
            if not f.completed:
                try:
                    f.part.unlink(missing_ok=True)
                except OSError:
                    pass
        for d in t.created_dirs:  # убрать оставшиеся пустыми папки, созданные этой передачей
            for cur, _, _ in os.walk(d, topdown=False):
                try:
                    os.rmdir(cur)
                except OSError:
                    pass

    # --- приём данных ---

    def _receive(self, t: IncomingTransfer, conn) -> None:
        writer = _FileWriter(t)
        try:
            offsets = [f.size if f.completed else writer.existing_size(f) for f in t.files]
            t.done_bytes = sum(offsets)
            t.reset_speed()
            send_json(conn, {"ok": True, "offsets": offsets,
                             "done": [f.completed for f in t.files], "paused": t.paused})
            t.sock = conn
            t.state, t.message = State.ACTIVE, ""
            if t.cancelled:
                t.send_control(Frame.CANCEL)

            while True:
                kind, payload = recv_frame(conn)
                if kind == Frame.DATA:
                    writer.write(payload)
                elif kind == Frame.FILE:
                    info = json.loads(payload)
                    writer.open(int(info["i"]), int(info["offset"]))
                elif kind == Frame.PAUSE:
                    t.paused = True
                elif kind == Frame.RESUME:
                    t.paused = False
                elif kind == Frame.HEARTBEAT:
                    pass
                elif kind == Frame.CANCEL:
                    raise TransferCancelled("Отправитель отменил передачу")
                elif kind == Frame.END:
                    if t.cancelled:
                        raise TransferCancelled("Передача отменена")
                    if not all(f.completed for f in t.files):
                        raise ProtocolError("передача завершилась не полностью")
                    with t.wlock:
                        send_frame(conn, Frame.ACK)
                    t.finish(State.DONE, f"Получено: {files_word(t.count)}, {human_size(t.total)}")
                    return
                else:
                    raise ProtocolError(f"неожиданный кадр {kind.name}")
        except TransferCancelled as e:
            writer.close()
            self._discard(t)
            t.finish(State.CANCELLED, str(e))
        except StorageError as e:
            writer.close()
            try:
                with t.wlock:
                    send_frame(conn, Frame.ERROR, str(e).encode("utf-8"))
            except OSError:
                pass
            self._discard(t)
            t.finish(State.ERROR, str(e))
        except Exception:
            writer.close()
            if t.cancelled:
                self._discard(t)
                t.finish(State.CANCELLED, "Передача отменена")
            elif not t.finished:
                t.state = State.INTERRUPTED
                t.message = "Связь прервана — ждём, когда отправитель переподключится"
                t.interrupted_at = time.monotonic()
        finally:
            writer.close()
            t.sock = None


class _FileWriter:
    """Пишет текущий файл передачи в .part и переименовывает по завершении."""

    def __init__(self, t: IncomingTransfer):
        self.t = t
        self.file = None
        self.fh = None
        self.pos = 0

    @staticmethod
    def existing_size(f: IncomingFile) -> int:
        try:
            return min(f.part.stat().st_size, f.size)
        except OSError:
            return 0

    def open(self, index: int, offset: int) -> None:
        self.close()
        f = self.t.files[index]
        if f.completed or not 0 <= offset <= f.size:
            raise ProtocolError("некорректное начало файла")
        try:
            f.target.parent.mkdir(parents=True, exist_ok=True)
            fh = open(f.part, "r+b" if f.part.exists() else "wb")
            fh.truncate(offset)
            fh.seek(offset)
        except OSError as e:
            raise StorageError(f"не удалось создать {f.target.name}: {e}")
        self.file, self.fh, self.pos = f, fh, offset
        if offset == f.size:
            self._finalize()

    def write(self, data: bytes) -> None:
        if self.file is None:
            raise ProtocolError("данные без файла")
        if self.pos + len(data) > self.file.size:
            raise ProtocolError("лишние данные")
        if not self.t.cancelled:
            try:
                self.fh.write(data)
            except OSError as e:
                raise StorageError(f"ошибка записи: {e}")
        self.pos += len(data)
        self.t.add(len(data))
        if self.pos == self.file.size:
            self._finalize()

    def _finalize(self) -> None:
        f = self.file
        self.close()
        if self.t.cancelled:
            return
        try:
            os.replace(f.part, f.target)
        except OSError as e:
            raise StorageError(f"не удалось сохранить {f.target.name}: {e}")
        f.completed = True

    def close(self) -> None:
        if self.fh is not None:
            self.fh.close()
        self.fh = None
        self.file = None
