"""Взаимодействие с ОС."""

import os
import subprocess
import sys
from pathlib import Path


def open_path(path) -> None:
    """Открыть папку в проводнике / Finder / файловом менеджере."""
    path = Path(path)
    path.mkdir(parents=True, exist_ok=True)
    if hasattr(os, "startfile"):
        os.startfile(path)
    else:
        subprocess.Popen(["open" if sys.platform == "darwin" else "xdg-open", str(path)])
