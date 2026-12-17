"""Виджеты: список устройств и список передач."""

import tkinter as tk
from tkinter import ttk
from typing import Callable

from ..net.discovery import Peer
from ..transfer.models import Direction, State, Transfer
from ..utils.format import files_word, human_size, human_time
from ..utils.system import open_path
from .dialogs import confirm_cancel


class DeviceList(ttk.Frame):
    def __init__(self, master, on_activate: Callable[[], None]):
        super().__init__(master)
        self.tree = ttk.Treeview(self, columns=("name", "ip", "status"), show="headings",
                                 selectmode="browse", height=5)
        for col, title, width in (("name", "Имя", 200), ("ip", "IP", 130), ("status", "Статус", 150)):
            self.tree.heading(col, text=title)
            self.tree.column(col, width=width, anchor="w")
        self.tree.pack(side="left", fill="both", expand=True)
        scroll = ttk.Scrollbar(self, orient="vertical", command=self.tree.yview)
        scroll.pack(side="right", fill="y")
        self.tree.configure(yscrollcommand=scroll.set)
        self.tree.bind("<Double-1>", lambda _e: on_activate())
        self.empty = ttk.Label(self.tree, foreground="#888", justify="center",
                               text="Ищем устройства…\nНа другом компьютере тоже должна быть запущена EasyTransfer")

    def selected_id(self):
        sel = self.tree.selection()
        return sel[0] if sel else None

    def update_peers(self, peers: dict[str, Peer]) -> None:
        for iid in self.tree.get_children():
            if iid not in peers:
                self.tree.delete(iid)
        for pid, p in sorted(peers.items(), key=lambda kv: kv[1].name.lower()):
            values = (p.name, p.ip, "🟢 готов принять" if p.receiving else "⚪ приём выкл")
            if self.tree.exists(pid):
                self.tree.item(pid, values=values)
            else:
                self.tree.insert("", "end", iid=pid, values=values)
        if peers:
            self.empty.place_forget()
        else:
            self.empty.place(relx=0.5, rely=0.55, anchor="center")


def describe(t: Transfer) -> str:
    """Строка состояния передачи."""
    pct = f"{t.done_bytes * 100 // t.total}%" if t.total else "0%"
    amount = f"{human_size(t.done_bytes)} из {human_size(t.total)}"
    if t.state == State.DONE:
        return "✅ " + t.message
    if t.state == State.ERROR:
        return "❌ " + t.message
    if t.state == State.CANCELLED:
        return "✖ " + t.message
    if t.state in (State.PREPARING, State.WAITING):
        return "⏳ " + t.message + ("  (на паузе)" if t.paused else "")
    if t.state in (State.RECONNECTING, State.INTERRUPTED):
        return f"⚠ {t.message}  •  {pct}"
    if t.paused:
        return f"⏸ Пауза  •  {pct}  •  {amount}"
    text = f"{pct}  •  {amount}"
    speed = t.speed()
    if speed > 0:
        text += f"  •  {human_size(speed)}/с  •  осталось {human_time((t.total - t.done_bytes) / speed)}"
    return text


class TransferRow(ttk.Frame):
    def __init__(self, master, transfer: Transfer, on_remove: Callable[["TransferRow"], None]):
        super().__init__(master, padding=(8, 6))
        self.t = transfer
        self.on_remove = on_remove
        self.columnconfigure(0, weight=1)
        self.title = ttk.Label(self, font=("Segoe UI", 9, "bold"))
        self.title.grid(row=0, column=0, sticky="w")
        self.bar = ttk.Progressbar(self, maximum=1)
        self.bar.grid(row=1, column=0, sticky="ew", pady=3)
        self.info = ttk.Label(self, foreground="#555")
        self.info.grid(row=2, column=0, sticky="w")

        btns = ttk.Frame(self)
        btns.grid(row=0, column=1, rowspan=3, sticky="e", padx=(8, 0))
        self.pause_btn = ttk.Button(btns, width=13, command=self._toggle_pause)
        self.cancel_btn = ttk.Button(btns, text="✖ Отмена", width=10, command=self._cancel)
        self.open_btn = ttk.Button(btns, text="📂 Открыть", width=10,
                                   command=lambda: open_path(self.t.folder))
        self.clear_btn = ttk.Button(btns, text="Убрать", width=8, command=lambda: self.on_remove(self))
        self.pause_btn.pack(side="left", padx=2)
        self.cancel_btn.pack(side="left", padx=2)
        self._finished_shown = False

    def _toggle_pause(self):
        self.t.resume() if self.t.paused else self.t.pause()

    def _cancel(self):
        if confirm_cancel(self.winfo_toplevel()):
            self.t.cancel()

    def refresh(self) -> None:
        t = self.t
        arrow, where = ("⬆", f"→ {t.peer}") if t.direction == Direction.OUT else ("⬇", f"от {t.peer}")
        icon = "📁" if t.is_folder else "📄"
        details = f"  ({files_word(t.count)}, {human_size(t.total)})" if t.count else ""
        self.title.configure(text=f"{arrow} {icon} {t.title} {where}{details}")
        self.bar.configure(maximum=max(t.total, 1),
                           value=t.total if t.state == State.DONE else t.done_bytes)
        self.info.configure(text=describe(t))

        if t.finished and not self._finished_shown:
            self._finished_shown = True
            self.pause_btn.pack_forget()
            self.cancel_btn.pack_forget()
            if t.direction == Direction.IN and t.state == State.DONE:
                self.open_btn.pack(side="left", padx=2)
            self.clear_btn.pack(side="left", padx=2)
        elif not t.finished:
            self.pause_btn.configure(text="▶ Продолжить" if t.paused else "⏸ Пауза")


class TransferList(ttk.LabelFrame):
    """Прокручиваемый список передач, новые сверху."""

    def __init__(self, master):
        super().__init__(master, text="Передачи")
        self.canvas = tk.Canvas(self, highlightthickness=0, borderwidth=0)
        scroll = ttk.Scrollbar(self, orient="vertical", command=self.canvas.yview)
        self.inner = ttk.Frame(self.canvas)
        self.canvas.create_window((0, 0), window=self.inner, anchor="nw", tags="inner")
        self.canvas.configure(yscrollcommand=scroll.set)
        self.canvas.pack(side="left", fill="both", expand=True)
        scroll.pack(side="right", fill="y")
        self.inner.bind("<Configure>", lambda _e: self.canvas.configure(scrollregion=self.canvas.bbox("all")))
        self.canvas.bind("<Configure>", lambda e: self.canvas.itemconfigure("inner", width=e.width))
        self.canvas.bind("<Enter>", lambda _e: self.canvas.bind_all("<MouseWheel>", self._on_wheel))
        self.canvas.bind("<Leave>", lambda _e: self.canvas.unbind_all("<MouseWheel>"))
        self.placeholder = ttk.Label(self.inner, text="Пока ничего не передавалось", foreground="#888")
        self.placeholder.pack(pady=20)
        self.rows: list[TransferRow] = []
        self._separators: dict[TransferRow, ttk.Separator] = {}

    def _on_wheel(self, e):
        self.canvas.yview_scroll(-e.delta // 120, "units")

    def add(self, t: Transfer) -> None:
        self.placeholder.pack_forget()
        row = TransferRow(self.inner, t, self.remove)
        if self.rows:
            row.pack(fill="x", before=self.rows[-1])
        else:
            row.pack(fill="x")
        sep = ttk.Separator(self.inner)
        sep.pack(fill="x", after=row)
        self.rows.append(row)
        self._separators[row] = sep

    def remove(self, row: TransferRow) -> None:
        self.rows.remove(row)
        self._separators.pop(row).destroy()
        row.destroy()
        if not self.rows:
            self.placeholder.pack(pady=20)

    def refresh(self) -> None:
        for row in self.rows:
            row.refresh()

    def active(self) -> list[Transfer]:
        return [r.t for r in self.rows if not r.t.finished]
