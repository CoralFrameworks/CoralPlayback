"""Serves a DASH segment slowly so a client can start reading before the file is complete."""
import http.server
import os
import sys
import time

ROOT = os.path.abspath(sys.argv[2])
PORT = int(sys.argv[1])
SEGMENT_SUFFIXES = (".m4s", ".mp4")


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=ROOT, **kwargs)

    def log_message(self, *args):
        pass

    def do_GET(self):
        path = self.translate_path(self.path)
        if not os.path.isfile(path) or not path.endswith(SEGMENT_SUFFIXES):
            return super().do_GET()
        length = os.path.getsize(path)
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(length))
        self.end_headers()
        with open(path, "rb") as handle:
            while True:
                chunk = handle.read(32 * 1024)
                if not chunk:
                    break
                self.wfile.write(chunk)
                self.wfile.flush()
                time.sleep(0.05)


http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
