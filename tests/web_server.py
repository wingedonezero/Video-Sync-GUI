"""A small web server on this machine for the tests of the app's downloads
(test_fetch.py, test_romaji.py): no test fetches anything from outside.

    site = Site()                       http://127.0.0.1:<a free port>
    site = Site(tls=(cert, key))        https, with that certificate
    site.routes["/file"] = ("body", b"...")              200 with the bytes; a request for the rest of
                                                         the file from some byte on ("Range") gets that
    site.routes["/cut"] = ("cut", b"...", 100)           says the whole size, sends 100 bytes, hangs up
    site.routes["/whole"] = ("no_ranges", b"...")        always the whole file, whatever is asked
    site.routes["/slow"] = ("slow", b"...", 20000, 0.05) the file in pieces of 20,000 bytes, 0.05 s apart
    site.routes["/moved"] = ("redirect", "/file")        302 to an address
    site.routes["/gone"] = ("status", 500, b"sorry")     another answer
    site.routes["/short"] = ("short", b"...")            says more bytes are coming than it sends
    site.routes["/plain"] = ("no_length", b"...")        no size said: the body ends with the connection
    site.requests                                        every request: (path, headers)

Anything else is a 404. make_certificate() makes a self-signed certificate
with the machine's openssl program (the tests that need one are skipped
where there is none).
"""

import shutil
import socket
import ssl
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


class _Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_args):
        pass

    def do_GET(self):
        site = self.server.site
        site.requests.append((self.path, dict(self.headers)))
        route = site.routes.get(self.path)
        if route is None:
            self.send_error(404)
            return
        kind = route[0]
        if kind == "body":
            data, asked = route[1], self.headers.get("Range")
            if asked and asked.startswith("bytes=") and asked.endswith("-"):
                start = int(asked[len("bytes="):-1])
                if start >= len(data):
                    self.send_response(416)
                    self.send_header("Content-Range", f"bytes */{len(data)}")
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                self.send_response(206)
                self.send_header("Content-Range", f"bytes {start}-{len(data) - 1}/{len(data)}")
                self.send_header("Content-Length", str(len(data) - start))
                self.end_headers()
                self.wfile.write(data[start:])
                return
            self.send_response(200)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        elif kind == "no_ranges":
            self.send_response(200)
            self.send_header("Content-Length", str(len(route[1])))
            self.end_headers()
            self.wfile.write(route[1])
        elif kind == "slow":
            self.send_response(200)
            self.send_header("Content-Length", str(len(route[1])))
            self.end_headers()
            try:
                for at in range(0, len(route[1]), route[2]):
                    self.wfile.write(route[1][at:at + route[2]])
                    self.wfile.flush()
                    time.sleep(route[3])
            except OSError:
                pass  # (the client stopped)
            self.close_connection = True
        elif kind == "cut":
            self.send_response(200)
            self.send_header("Content-Length", str(len(route[1])))
            self.end_headers()
            self.wfile.write(route[1][:route[2]])
            self.wfile.flush()
            self.close_connection = True
        elif kind == "redirect":
            self.send_response(302)
            self.send_header("Location", route[1])
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif kind == "status":
            self.send_response(route[1])
            self.send_header("Content-Length", str(len(route[2])))
            self.end_headers()
            self.wfile.write(route[2])
        elif kind == "short":
            self.send_response(200)
            self.send_header("Content-Length", str(len(route[1]) + 900))
            self.end_headers()
            self.wfile.write(route[1])
            self.wfile.flush()
            self.close_connection = True
        elif kind == "no_length":
            self.send_response(200)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(route[1])
            self.close_connection = True


class _Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        pass  # (a client that turns a certificate down hangs up in the middle: not worth a traceback)


class Site:
    def __init__(self, tls: tuple[Path, Path] | None = None) -> None:
        self.routes: dict = {}
        self.requests: list = []
        self._server = _Server(("127.0.0.1", 0), _Handler)
        self._server.site = self
        self.scheme = "http"
        if tls is not None:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(str(tls[0]), str(tls[1]))
            self._server.socket = context.wrap_socket(self._server.socket, server_side=True)
            self.scheme = "https"
        self.port = self._server.server_address[1]
        self._thread = threading.Thread(target=self._server.serve_forever, daemon=True)
        self._thread.start()

    def url(self, path: str, host: str = "127.0.0.1") -> str:
        return f"{self.scheme}://{host}:{self.port}{path}"

    def close(self) -> None:
        self._server.shutdown()
        self._server.server_close()


def closed_port() -> int:
    """A port of this machine nothing listens on."""
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def make_certificate(folder: Path, name: str, names: str) -> tuple[Path, Path] | None:
    """A self-signed certificate for the names (as openssl's subjectAltName takes them), or None without openssl."""
    if shutil.which("openssl") is None:
        return None
    cert, key = folder / f"{name}.pem", folder / f"{name}.key"
    made = subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(key), "-out", str(cert), "-days", "3",
                           "-subj", "/CN=vsg test", "-addext", f"subjectAltName={names}"], capture_output=True, text=True)
    return (cert, key) if made.returncode == 0 else None
