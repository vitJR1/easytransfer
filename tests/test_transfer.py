"""Интеграционные тесты: два экземпляра TransferService на localhost."""

import filecmp
import os
import socket
import tempfile
import threading
import time
import unittest
from pathlib import Path

from easytransfer.config import PROTO, Settings
from easytransfer.core import TransferService
from easytransfer.net.discovery import Peer
from easytransfer.net.protocol import recv_json, send_json
from easytransfer.transfer.models import State


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait(cond, timeout=20.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if cond():
            return True
        time.sleep(0.02)
    return False


class StateRecorder:
    """Фоново записывает все состояния передачи и минимальный прогресс после переподключения."""

    def __init__(self, t):
        self.t = t
        self.states = []
        self._stop = False
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        while not self._stop:
            if not self.states or self.states[-1] != self.t.state:
                self.states.append(self.t.state)
            time.sleep(0.002)

    def stop(self):
        self._stop = True


class TransferTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)
        self.answer = True
        self.incoming = []
        self.rs = Settings(transfer_port=free_port(), save_dir=self.dir / "out", discovery=False)
        self.ss = Settings(transfer_port=free_port(), save_dir=self.dir / "unused", discovery=False)
        self.recv = TransferService(self.rs, ask=lambda s, p: self.answer, on_new=self.incoming.append)
        self.send = TransferService(self.ss, ask=lambda s, p: True, on_new=lambda t: None)
        self.recv.start()
        self.send.start()
        self.recv.receiving = True
        self.peer = Peer("r", "R", "127.0.0.1", self.rs.transfer_port, True)

        self.tree = self.dir / "src" / "Фото 2024"
        (self.tree / "sub" / "deep").mkdir(parents=True)
        (self.tree / "empty").mkdir()
        (self.tree / "a.bin").write_bytes(os.urandom(1_500_000))
        (self.tree / "sub" / "b.txt").write_text("привет", encoding="utf-8")
        (self.tree / "sub" / "deep" / "zero.dat").write_bytes(b"")
        self.big = self.dir / "src" / "big.bin"
        self.big.write_bytes(os.urandom(30_000_000))

    def tearDown(self):
        self.ss.chunk_delay = 0
        self.recv.close()
        self.send.close()
        time.sleep(0.1)
        self._tmp.cleanup()

    def out(self):
        return self.rs.save_dir

    def parts_left(self):
        return list(self.out().rglob("*.part"))

    def start_slow(self, paths, delay=0.02):
        self.ss.chunk_delay = delay
        t = self.send.send(self.peer, paths)
        self.assertTrue(wait(lambda: t.done_bytes > 1_000_000))
        return t, self.incoming[-1]

    # --- сценарии ---

    def test_folder_roundtrip(self):
        t = self.send.send(self.peer, [self.tree])
        self.assertTrue(wait(lambda: t.finished))
        self.assertEqual(t.state, State.DONE, t.message)
        dst = self.out() / "Фото 2024"
        for rel in ["a.bin", "sub/b.txt", "sub/deep/zero.dat"]:
            self.assertTrue(filecmp.cmp(self.tree / rel, dst / rel, shallow=False), rel)
        self.assertTrue((dst / "empty").is_dir())
        self.assertEqual(self.incoming[-1].state, State.DONE)

    def test_same_name_gets_suffix(self):
        for _ in range(2):
            t = self.send.send(self.peer, [self.tree, self.big])
            self.assertTrue(wait(lambda: t.finished))
            self.assertEqual(t.state, State.DONE, t.message)
        self.assertTrue((self.out() / "Фото 2024 (1)" / "sub" / "b.txt").exists())
        self.assertTrue((self.out() / "big (1).bin").exists())

    def test_rejected_when_receiving_off(self):
        self.recv.receiving = False
        t = self.send.send(self.peer, [self.big])
        self.assertTrue(wait(lambda: t.finished))
        self.assertEqual(t.state, State.ERROR)
        self.assertIn("выключен", t.message)

    def test_declined_by_user(self):
        self.answer = False
        t = self.send.send(self.peer, [self.big])
        self.assertTrue(wait(lambda: t.finished))
        self.assertEqual(t.state, State.ERROR)
        self.assertIn("отклонил", t.message)
        self.assertFalse(self.out().exists() and any(self.out().iterdir()))

    def test_pause_resume_both_sides(self):
        t, rt = self.start_slow([self.big])
        t.pause()
        time.sleep(0.4)
        b = t.done_bytes
        time.sleep(1.0)
        self.assertEqual(t.done_bytes, b, "данные идут во время паузы")
        self.assertTrue(rt.paused, "получатель не видит паузу")
        t.resume()
        self.assertTrue(wait(lambda: t.done_bytes > b + 500_000))
        self.assertFalse(rt.paused)

        rt.pause()
        time.sleep(0.4)
        b = t.done_bytes
        time.sleep(1.0)
        self.assertEqual(t.done_bytes, b, "пауза получателя не остановила отправителя")
        self.assertTrue(t.paused)
        rt.resume()
        self.ss.chunk_delay = 0
        self.assertTrue(wait(lambda: t.finished))
        self.assertEqual(t.state, State.DONE, t.message)
        self.assertTrue(filecmp.cmp(self.big, self.out() / "big.bin", shallow=False))

    def _check_resume_after(self, break_connection):
        t, rt = self.start_slow([self.big])
        rec = StateRecorder(t)
        before = rt.done_bytes
        break_connection(t, rt)
        self.assertTrue(wait(lambda: State.RECONNECTING in rec.states, 40), rec.states)
        self.assertTrue(wait(lambda: rec.states[-1] == State.ACTIVE and t.done_bytes > before, 20), rec.states)
        self.assertGreater(t.done_bytes, before - 2_000_000, "докачка началась не с места обрыва")
        self.ss.chunk_delay = 0
        self.assertTrue(wait(lambda: t.finished, 60))
        rec.stop()
        self.assertEqual(t.state, State.DONE, t.message)
        self.assertEqual(rt.state, State.DONE, rt.message)
        self.assertTrue(filecmp.cmp(self.big, self.out() / "big.bin", shallow=False))
        self.assertEqual(self.parts_left(), [])

    def test_resume_after_receiver_side_drop(self):
        self._check_resume_after(lambda t, rt: rt.sock.shutdown(socket.SHUT_RDWR))

    def test_resume_after_sender_side_drop(self):
        self._check_resume_after(lambda t, rt: t.sock.shutdown(socket.SHUT_RDWR))

    def test_cancel_by_receiver(self):
        t, rt = self.start_slow([self.big])
        rt.cancel()
        self.assertTrue(wait(lambda: t.finished and rt.finished))
        self.assertEqual((t.state, rt.state), (State.CANCELLED, State.CANCELLED))
        self.assertIn("Получатель", t.message)
        self.assertEqual(self.parts_left(), [])

    def test_cancel_by_sender_cleans_folder(self):
        t, rt = self.start_slow([self.dir / "src"])
        t.cancel()
        self.assertTrue(wait(lambda: t.finished and rt.finished))
        self.assertEqual((t.state, rt.state), (State.CANCELLED, State.CANCELLED))
        self.assertIn("Отправитель", rt.message)
        self.assertEqual(self.parts_left(), [])

    def test_cancel_while_waiting_for_confirmation(self):
        gate = threading.Event()
        self.recv.receiver.ask = lambda s, p: gate.wait(5) and False
        t = self.send.send(self.peer, [self.big])
        self.assertTrue(wait(lambda: t.state == State.WAITING))
        t.cancel()
        self.assertTrue(wait(lambda: t.finished, 5))
        self.assertEqual(t.state, State.CANCELLED)
        gate.set()

    def test_malicious_paths_rejected(self):
        for i, bad in enumerate(["../evil.txt", "a/../../evil.txt", "/abs.txt"]):
            with socket.create_connection(("127.0.0.1", self.rs.transfer_port)) as s:
                send_json(s, {"proto": PROTO, "id": f"x{i}", "sender": "evil",
                              "files": [{"path": bad, "size": 1}], "dirs": []})
                resp = recv_json(s)
            self.assertFalse(resp["ok"], bad)
        self.assertEqual(list(self.dir.rglob("evil.txt")), [])

    def test_old_protocol_rejected(self):
        with socket.create_connection(("127.0.0.1", self.rs.transfer_port)) as s:
            send_json(s, {"proto": "easytransfer/1", "id": "x"})
            resp = recv_json(s)
        self.assertFalse(resp["ok"])
        self.assertIn("версия", resp["reason"])


if __name__ == "__main__":
    unittest.main()
