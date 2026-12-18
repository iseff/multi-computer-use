"""Only the browser workspace gets a socket. Permit HTTPS to task hosts only."""
import ipaddress
import re
import select
import socket
import socketserver
import threading
from urllib.parse import urlsplit


def destinations(task):
    links = re.findall(r'https://[^\s<>"\x27]+', task)
    result = []
    for link in links:
        link = link.rstrip('.,;!)')
        url = urlsplit(link)
        if (url.hostname and re.fullmatch('[a-z0-9.-]+', url.hostname)
                and url.netloc.lower() == url.hostname and len(link) <= 500):
            result.append(link)
    return result[:6]


class Tunnel(socketserver.BaseRequestHandler):
    def handle(self):
        client = self.request
        client.settimeout(12)
        try:
            buf = b''
            while b'\r\n\r\n' not in buf and len(buf) < 8192:
                data = client.recv(2048)
                if not data:
                    return
                buf += data
            match = re.fullmatch(rb'CONNECT ([a-z0-9.-]+):443 HTTP/1\.[01]', buf.split(b'\r\n')[0])
            if not match or (host := match[1].decode()) not in self.server.allowed:
                client.sendall(b'HTTP/1.1 403 Forbidden\r\n\r\n')
                return
            for family, kind, proto, _, address in socket.getaddrinfo(host, 443, type=socket.SOCK_STREAM):
                ip = ipaddress.ip_address(address[0])
                if not ip.is_global or ip.is_multicast:
                    continue
                with socket.socket(family, kind, proto) as peer:
                    peer.settimeout(10)
                    try:
                        peer.connect(address)
                    except OSError:
                        continue
                    client.sendall(b'HTTP/1.1 200 OK\r\n\r\n')
                    while ready := select.select([client, peer], [], [], 30)[0]:
                        for source in ready:
                            data = source.recv(65536)
                            if not data:
                                return
                            (peer if source is client else client).sendall(data)
                    return
        except OSError:
            pass


def start(path, links):
    server = socketserver.ThreadingUnixStreamServer(path, Tunnel)
    server.daemon_threads = True
    server.allowed = {urlsplit(link).hostname for link in links}
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server
