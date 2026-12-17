"""Диалоги."""

from pathlib import Path
from tkinter import messagebox

from ..transfer.paths import Plan
from ..utils.format import files_word, human_size


def confirm_incoming(root, sender: str, plan: Plan, save_dir: Path) -> bool:
    lines = []
    for name, info in list(plan.tops.items())[:10]:
        if info.kind == "dir":
            lines.append(f"  📁 {name} — {files_word(info.count)}, {human_size(info.size)}")
        else:
            lines.append(f"  📄 {name} — {human_size(info.size)}")
    if len(plan.tops) > 10:
        lines.append(f"  … и ещё {len(plan.tops) - 10}")

    root.deiconify()
    root.lift()
    root.attributes("-topmost", True)
    try:
        return messagebox.askyesno(
            "Входящие файлы",
            f"{sender} хочет отправить вам {files_word(len(plan.files))}, {human_size(plan.total)}:\n\n"
            + "\n".join(lines) + f"\n\nСохранить в {save_dir}?", parent=root)
    finally:
        root.attributes("-topmost", False)


def confirm_cancel(root) -> bool:
    return messagebox.askyesno("EasyTransfer", "Отменить передачу?\n"
                               "Недокачанные файлы будут удалены у получателя.", parent=root)
