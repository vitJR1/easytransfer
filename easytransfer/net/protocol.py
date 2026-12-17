"""Протокол передачи поверх TCP.

Соединение:
  1. отправитель -> заголовок (JSON): {"proto", "id", "sender", "files": [{"path", "size"}], "dirs": [...]}
  2. получатель  -> ответ (JSON):    {"ok": true, "offsets": [...], "done": [...], "paused": bool}
                                  или {"ok": false, "reason": str, "retry"?: bool, "cancelled"?: bool}
                                  или {"ok": true, "complete": true} — передача уже завершена
  3. дальше в обе стороны идут кадры (Frame).

JSON-сообщение: 4 байта длины + UTF-8.
Кадр: 1 байт типа + 4 байта длины + данные.
"""

import json
import struct
from enum import Enum

from ..config import CHUNK, MAX_HEADER


class Frame(Enum):
    # отправитель -> получатель
    FILE = b"F"         # начало файла: {"i": индекс, "offset": с какого байта}
    DATA = b"D"         # блок данных текущего файла
    HEARTBEAT = b"H"    # «я жив» во время паузы
    END = b"E"          # всё отправлено
    # получатель -> отправитель
    ACK = b"K"          # всё получено и сохранено
    ERROR = b"X"        # ошибка у получателя (текст)
    # в обе стороны
    PAUSE = b"P"
    RESUME = b"R"
    CANCEL = b"C"


class ProtocolError(ValueError):
    """Собеседник прислал что-то не по протоколу."""


def recv_exact(sock, n: int) -> bytes:
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        r = sock.recv_into(view[got:], n - got)
        if not r:
            raise ConnectionError("соединение закрыто")
        got += r
    return bytes(buf)


def send_json(sock, obj) -> None:
    data = json.dumps(obj).encode("utf-8")
    sock.sendall(struct.pack("!I", len(data)) + data)


def recv_json(sock):
    (length,) = struct.unpack("!I", recv_exact(sock, 4))
    if length > MAX_HEADER:
        raise ProtocolError("слишком большой заголовок")
    try:
        return json.loads(recv_exact(sock, length).decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as e:
        raise ProtocolError(f"некорректный JSON: {e}") from e


def send_frame(sock, kind: Frame, payload: bytes = b"") -> None:
    sock.sendall(struct.pack("!cI", kind.value, len(payload)))
    if payload:
        sock.sendall(payload)


def recv_frame(sock, idle_ok: bool = False) -> tuple[Frame, bytes]:
    """Прочитать кадр. idle_ok — не считать тайм-аут ожидания кадра ошибкой."""
    while True:
        try:
            first = sock.recv(1)
            break
        except TimeoutError:
            if not idle_ok:
                raise
    if not first:
        raise ConnectionError("соединение закрыто")
    try:
        kind = Frame(first)
    except ValueError:
        raise ProtocolError(f"неизвестный кадр {first!r}") from None
    (length,) = struct.unpack("!I", recv_exact(sock, 4))
    if length > 2 * CHUNK:
        raise ProtocolError("слишком большой кадр")
    return kind, (recv_exact(sock, length) if length else b"")
