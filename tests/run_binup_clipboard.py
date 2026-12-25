#!/usr/bin/env python3
"""Exercise the GTK popup using an isolated X display and mock Binup server."""
import json
import os
import pathlib
import struct
import subprocess
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

root = pathlib.Path(__file__).resolve().parents[1]
session = "/uploads/" + "a" * 48
commits = []


class Binup(BaseHTTPRequestHandler):
    def reply(self, body):
        data = (body if isinstance(body, str) else json.dumps(body)).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/items":
            self.reply([dict(item, mime="application/octet-stream", url=f"/file/{i}?revision=updated")
                        for i, item in enumerate(commits[-1][0])] if commits else [])
        else:
            assert self.path == "/"
            self.reply(f'<input name="csrf" value="{"f" * 64}"><input name="revision" value="original">')

    def do_POST(self):
        assert self.headers["X-CSRF-Token"] == "f" * 64
        if self.path == "/uploads":
            request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            assert request["action"] == "append" and request["revision"] == "original"
            self.server.items = request["items"]
            self.server.data = [bytearray() for _ in self.server.items]
            self.reply({"id": "a" * 48})
        else:
            assert self.path == session + "/commit"
            assert all(item["size"] == len(data) for item, data in zip(self.server.items, self.server.data))
            commits.append((self.server.items, self.server.data))
            self.reply({"revision": "updated"})

    def do_PUT(self):
        assert self.path.startswith(session + "/")
        index, offset = self.path[len(session) + 1:].split("?offset=")
        data = self.server.data[int(index)]
        assert int(offset) == len(data)
        data.extend(self.rfile.read(int(self.headers["Content-Length"])))
        self.reply({"offset": len(data)})


with tempfile.TemporaryDirectory() as temp, HTTPServer(("127.0.0.1", 0), Binup) as server:
    directory = pathlib.Path(temp)
    (directory / "Downloads").mkdir()
    sample = b"\x00\xab\xff\x01" * (1024 * 1024 + 1)
    (directory / "Łódź #1.bin").write_bytes(sample)
    (directory / "b.txt").write_bytes(b"second")
    binary = directory / "test"
    flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "gtk+-3.0", "libcurl",
                                     "json-glib-1.0", "gstreamer-1.0", "gstreamer-app-1.0",
                                     "gstreamer-video-1.0"], text=True).split()
    subprocess.run(["g++", "-std=c++20", "-Wall", "-Wextra", "-Wpedantic",
                    "tests/binup_clipboard_gtk_test.cpp", "-Wl,--wrap=curl_easy_perform",
                    *flags, "-o", binary], cwd=root, check=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    subprocess.run(["xvfb-run", "-a", binary], check=True, timeout=45,
                   env=dict(os.environ, GDK_BACKEND="x11", TEST_ROOT=temp, HOME=temp, XDG_CACHE_HOME=temp,
                            XDG_CONFIG_HOME=temp, PORT=str(server.server_port)))
    server.shutdown()
    assert len(commits) == 4
    assert commits[0][1] == ["Zażółć 👋\nhttps://example.org/a?b=1".encode()]
    assert commits[0][0][0]["mime"] == "text/plain"
    assert commits[1][0][0]["mime"] == "image/png"
    png = commits[1][1][0]
    assert png.startswith(b"\x89PNG\r\n\x1a\n") and struct.unpack(">II", png[16:24]) == (960, 540)
    assert commits[2][1] == [sample]
    assert [i["name"] for i in commits[3][0]] == ["Łódź #1.bin", "b.txt"]
    assert commits[3][1] == [sample, b"second"]
    print("Verified UTF-8 text, full-size PNG, multi-chunk file and multi-file upload.")
