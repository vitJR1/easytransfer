"""Исключения передачи. Сетевые обрывы — это обычные OSError/ConnectionError."""


class TransferCancelled(Exception):
    """Передачу отменили (с любой стороны)."""


class FatalTransferError(Exception):
    """Ошибка, после которой переподключаться бессмысленно (отказ, файл изменился и т.п.)."""


class StorageError(Exception):
    """Получатель не может записать файлы на диск."""
