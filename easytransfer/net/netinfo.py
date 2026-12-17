"""Сведения о сетевых интерфейсах этого компьютера."""

import socket


def local_ipv4s() -> list[str]:
    ips = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            ips.add(info[4][0])
    except OSError:
        pass
    try:  # IP основного интерфейса (UDP connect ничего не отправляет)
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("10.255.255.255", 1))
        ips.add(s.getsockname()[0])
        s.close()
    except OSError:
        pass
    return sorted(ip for ip in ips if not ip.startswith(("127.", "169.254.")))


def broadcast_targets() -> set[str]:
    targets = {"255.255.255.255"}
    for ip in local_ipv4s():
        targets.add(ip.rsplit(".", 1)[0] + ".255")  # предполагаем сеть /24
    return targets
