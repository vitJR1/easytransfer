"""Главное окно. Связывает виджеты с TransferService.

Фоновые потоки не трогают tkinter: всё, что приходит из них, идёт через очередь
и обрабатывается в главном потоке (UiBridge).
"""

import queue
import threading
import time
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from ..config import APP_NAME, CONFIRM_TIMEOUT, Settings
from ..core import TransferService
from ..net.netinfo import local_ipv4s
from ..transfer.paths import Plan
from ..transfer.models import Transfer
from ..utils.system import open_path
from .dialogs import confirm_incoming
from .widgets import DeviceList, TransferList


class UiBridge:
    """Потокобезопасная передача событий из фоновых потоков в главный."""

    def __init__(self):
        self.queue: queue.Queue = queue.Queue()

    def on_new(self, t: Transfer) -> None:
        self.queue.put(("new", t))

    def ask(self, sender: str, plan: Plan) -> bool:
        """Блокирует фоновый поток, пока пользователь не ответит."""
        answer = {"ok": False}
        done = threading.Event()
        self.queue.put(("ask", (sender, plan, answer, done)))
        done.wait(CONFIRM_TIMEOUT)
        return answer["ok"]


class MainWindow:
    def __init__(self, root: tk.Tk, service: TransferService, bridge: UiBridge):
        self.root = root
        self.service = service
        self.bridge = bridge
        root.title(APP_NAME)
        root.geometry("660x660")
        root.minsize(520, 520)
        self._build()
        root.protocol("WM_DELETE_WINDOW", self._on_close)

    def _build(self) -> None:
        root, pad = self.root, {"padx": 10, "pady": 4}
        ips = ", ".join(local_ipv4s()) or "нет сети"
        ttk.Label(root, text=f"Это устройство: {self.service.name}  ({ips})",
                  foreground="#555").pack(anchor="w", **pad)
        ttk.Label(root, text="Устройства в сети", font=("Segoe UI", 11, "bold")).pack(anchor="w", padx=10)

        self.devices = DeviceList(root, on_activate=self._send_files)
        self.devices.pack(fill="x", **pad)

        buttons = ttk.Frame(root)
        buttons.pack(fill="x", **pad)
        ttk.Button(buttons, text="📤  Отправить файлы", command=self._send_files) \
            .pack(side="left", expand=True, fill="x", padx=(0, 4), ipady=6)
        ttk.Button(buttons, text="📁  Отправить папку", command=self._send_folder) \
            .pack(side="left", expand=True, fill="x", padx=4, ipady=6)
        self.recv_btn = ttk.Button(buttons, text="📥  Принять: выкл", command=self._toggle_receive)
        self.recv_btn.pack(side="left", expand=True, fill="x", padx=(4, 0), ipady=6)

        self.status = ttk.Label(root, text="Нажмите «Принять», чтобы другие могли отправлять вам файлы.")
        self.status.pack(anchor="w", **pad)

        self.transfers = TransferList(root)
        self.transfers.pack(fill="both", expand=True, padx=10, pady=4)

        link = ttk.Label(root, text=f"Папка для файлов: {self.service.save_dir}",
                         foreground="#0a5bd8", cursor="hand2")
        link.pack(anchor="w", padx=10, pady=(2, 8))
        link.bind("<Button-1>", lambda _e: open_path(self.service.save_dir))

    # --- действия ---

    def _toggle_receive(self) -> None:
        self.service.receiving = not self.service.receiving
        if self.service.receiving:
            self.recv_btn.configure(text="📥  Принять: ВКЛ ✓")
            self.status.configure(text="Приём включён — ваше устройство готово принимать файлы.")
        else:
            self.recv_btn.configure(text="📥  Принять: выкл")
            self.status.configure(text="Приём выключен. Начатые передачи продолжатся.")

    def _selected_peer(self):
        pid = self.devices.selected_id()
        if not pid:
            messagebox.showinfo(APP_NAME, "Выберите устройство в списке.")
            return None
        peer = self.service.peers().get(pid)
        if not peer:
            messagebox.showwarning(APP_NAME, "Устройство больше не в сети.")
            return None
        if not peer.receiving:
            messagebox.showwarning(APP_NAME, f"На «{peer.name}» приём выключен.\nПопросите нажать «Принять».")
            return None
        return peer

    def _send_files(self) -> None:
        peer = self._selected_peer()
        if peer:
            paths = filedialog.askopenfilenames(title=f"Файлы для {peer.name}")
            if paths:
                self.service.send(peer, paths)

    def _send_folder(self) -> None:
        peer = self._selected_peer()
        if peer:
            path = filedialog.askdirectory(title=f"Папка для {peer.name}", mustexist=True)
            if path:
                self.service.send(peer, [path])

    # --- циклы обновления ---

    def run(self) -> None:
        self._refresh_peers()
        self._tick()
        self.root.mainloop()

    def _refresh_peers(self) -> None:
        self.devices.update_peers(self.service.peers())
        self.root.after(1000, self._refresh_peers)

    def _tick(self) -> None:
        try:
            while True:
                kind, data = self.bridge.queue.get_nowait()
                if kind == "new":
                    self.transfers.add(data)
                elif kind == "ask":
                    sender, plan, answer, done = data
                    answer["ok"] = confirm_incoming(self.root, sender, plan, self.service.save_dir)
                    done.set()
        except queue.Empty:
            pass
        self.transfers.refresh()
        self.root.after(250, self._tick)

    def _on_close(self) -> None:
        active = self.transfers.active()
        if active and not messagebox.askyesno(
                APP_NAME, f"Незавершённых передач: {len(active)}.\n"
                "Если закрыть программу, они будут отменены. Закрыть?", parent=self.root):
            return
        for t in active:
            t.cancel()
        if active:
            time.sleep(0.2)  # дать уйти сигналам отмены
        self.service.close()
        self.root.destroy()


def main(settings: Settings | None = None) -> None:
    root = tk.Tk()
    bridge = UiBridge()
    service = TransferService(settings, ask=bridge.ask, on_new=bridge.on_new)
    try:
        service.start()
    except OSError as e:
        root.withdraw()
        messagebox.showerror(APP_NAME, f"Не удалось открыть порт {service.settings.transfer_port}.\n"
                             f"Возможно, программа уже запущена.\n\n{e}")
        root.destroy()
        return
    MainWindow(root, service, bridge).run()
