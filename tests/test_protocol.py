import socket
import struct
import unittest

from easytransfer.net.protocol import (Frame, ProtocolError, recv_frame, recv_json,
                                       send_frame, send_json)


class ProtocolTest(unittest.TestCase):
    def setUp(self):
        self.a, self.b = socket.socketpair()

    def tearDown(self):
        self.a.close()
        self.b.close()

    def test_json_roundtrip(self):
        send_json(self.a, {"привет": [1, 2, 3]})
        self.assertEqual(recv_json(self.b), {"привет": [1, 2, 3]})

    def test_frames_roundtrip(self):
        send_frame(self.a, Frame.DATA, b"x" * 1000)
        send_frame(self.a, Frame.PAUSE)
        self.assertEqual(recv_frame(self.b), (Frame.DATA, b"x" * 1000))
        self.assertEqual(recv_frame(self.b), (Frame.PAUSE, b""))

    def test_unknown_frame(self):
        self.a.sendall(struct.pack("!cI", b"Z", 0))
        with self.assertRaises(ProtocolError):
            recv_frame(self.b)

    def test_oversized_frame(self):
        self.a.sendall(struct.pack("!cI", b"D", 100 * 1024 * 1024))
        with self.assertRaises(ProtocolError):
            recv_frame(self.b)

    def test_closed_connection(self):
        self.a.close()
        with self.assertRaises(ConnectionError):
            recv_frame(self.b)

    def test_idle_ok_survives_timeout(self):
        self.b.settimeout(0.1)
        with self.assertRaises(TimeoutError):
            recv_frame(self.b)
        self.a.sendall(b"")  # ничего
        import threading
        threading.Timer(0.3, lambda: send_frame(self.a, Frame.ACK)).start()
        self.assertEqual(recv_frame(self.b, idle_ok=True), (Frame.ACK, b""))


if __name__ == "__main__":
    unittest.main()
