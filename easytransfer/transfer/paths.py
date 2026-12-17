"""Работа с путями: сбор файлов у отправителя и безопасная раскладка у получателя."""

import os
from dataclasses import dataclass, field
from pathlib import Path

RESERVED_NAMES = {"CON", "PRN", "AUX", "NUL",
                  *(f"COM{i}" for i in range(1, 10)), *(f"LPT{i}" for i in range(1, 10))}


# --- отправитель ---

@dataclass
class SourceFile:
    path: Path      # где лежит у отправителя
    rel: str        # относительный путь для получателя, через "/"
    size: int


@dataclass
class SourceSet:
    files: list[SourceFile] = field(default_factory=list)
    dirs: list[str] = field(default_factory=list)
    skipped: int = 0    # недоступные файлы

    @property
    def total(self) -> int:
        return sum(f.size for f in self.files)


def collect(paths) -> SourceSet:
    """Развернуть выбранные файлы и папки в плоский список."""
    result = SourceSet()
    for p in map(Path, paths):
        if not p.is_dir():
            result.files.append(SourceFile(p, p.name, p.stat().st_size))
            continue
        root = p.name or p.drive.rstrip(":\\/") or "folder"
        result.dirs.append(root)
        for cur, subdirs, names in os.walk(p):
            subdirs.sort()
            rel = Path(cur).relative_to(p).parts
            prefix = "/".join((root, *rel))
            if rel:
                result.dirs.append(prefix)
            for n in sorted(names):
                fp = Path(cur) / n
                try:
                    if not fp.is_file():
                        continue
                    size = fp.stat().st_size
                except OSError:
                    result.skipped += 1
                    continue
                result.files.append(SourceFile(fp, f"{prefix}/{n}", size))
    return result


# --- получатель ---

def clean_parts(path: str) -> list[str]:
    """Относительный путь от отправителя -> безопасный список имён.

    Запрещает '..', абсолютные пути и пустые имена, заменяет недопустимые в Windows
    символы, чтобы отправитель не мог записать файл за пределы папки приёма.
    """
    parts = str(path).replace("\\", "/").split("/")
    out = []
    for p in parts:
        p = "".join("_" if (c in '<>:"|?*' or ord(c) < 32) else c for c in p).strip().rstrip(". ")
        if not p or p in (".", ".."):
            raise ValueError(f"недопустимый путь {path!r}")
        if p.split(".")[0].upper() in RESERVED_NAMES:
            p = "_" + p
        out.append(p[:200])
    if len(out) > 100:
        raise ValueError("слишком глубокая вложенность")
    return out


def unique_name(folder: Path, name: str, is_dir: bool) -> str:
    """name, name (1), name (2)… — первое свободное в folder (учитывая .part)."""
    stem, suffix = (name, "") if is_dir else (Path(name).stem, Path(name).suffix)
    candidate, i = name, 1
    while (folder / candidate).exists() or (folder / (candidate + ".part")).exists():
        candidate = f"{stem} ({i}){suffix}"
        i += 1
    return candidate


@dataclass
class PlannedFile:
    parts: list[str]
    size: int


@dataclass
class TopItem:
    """Объект верхнего уровня во входящей передаче (файл или папка)."""
    kind: str       # "file" / "dir"
    count: int = 0
    size: int = 0


@dataclass
class Plan:
    files: list[PlannedFile]
    dirs: list[list[str]]
    tops: dict[str, TopItem]

    @property
    def total(self) -> int:
        return sum(f.size for f in self.files)

    @property
    def is_folder(self) -> bool:
        return any(t.kind == "dir" for t in self.tops.values())


def make_plan(header: dict) -> Plan:
    """Проверить список от отправителя. Ничего не создаёт на диске."""
    files, seen = [], set()
    for item in header["files"]:
        parts, size = clean_parts(item["path"]), int(item["size"])
        if size < 0:
            raise ValueError("отрицательный размер")
        key = tuple(p.lower() for p in parts)
        if key in seen:
            raise ValueError("повторяющиеся имена")
        seen.add(key)
        files.append(PlannedFile(parts, size))
    dirs = [clean_parts(d) for d in header.get("dirs", [])]
    if not files and not dirs:
        raise ValueError("пустой список")

    tops: dict[str, TopItem] = {}
    for f in files:
        kind = "file" if len(f.parts) == 1 else "dir"
        top = tops.setdefault(f.parts[0], TopItem(kind))
        if top.kind != kind:
            raise ValueError("файл и папка с одинаковым именем")
        top.count += 1
        top.size += f.size
    for parts in dirs:
        if tops.setdefault(parts[0], TopItem("dir")).kind != "dir":
            raise ValueError("файл и папка с одинаковым именем")
    return Plan(files, dirs, tops)
