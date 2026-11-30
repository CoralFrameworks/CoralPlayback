import http.server
import os
import re
import sys
import time
import urllib.parse

root = sys.argv[2]
log_path = sys.argv[3] if len(sys.argv) > 3 else None


class Handler(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=root, **kwargs)

    def do_GET(self):
        if log_path:
            with open(log_path, 'a', encoding='utf-8') as log:
                log.write(self.path + '\n')
        parsed = urllib.parse.urlparse(self.path)
        query = urllib.parse.parse_qs(parsed.query)
        if parsed.path.endswith('.m3u8') and '_HLS_msn' in query:
            target = int(query['_HLS_msn'][0])
            path = self.translate_path(parsed.path)
            deadline = time.time() + 5.0
            while time.time() < deadline:
                try:
                    with open(path, encoding='utf-8') as playlist:
                        count = playlist.read().count('#EXTINF')
                except OSError:
                    count = 0
                if count > target:
                    break
                time.sleep(0.05)
        super().do_GET()

    def send_head(self):
        path = self.translate_path(self.path)
        if not os.path.isfile(path):
            return super().send_head()
        size = os.path.getsize(path)
        start, end = 0, size - 1
        rng = self.headers.get('Range')
        if rng:
            match = re.match(r'bytes=(\d+)-(\d*)', rng)
            if match:
                start = int(match.group(1))
                end = int(match.group(2)) if match.group(2) else size - 1
                end = min(end, size - 1)
        length = end - start + 1
        handle = open(path, 'rb')
        handle.seek(start)
        self.send_response(206 if rng else 200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(length))
        if rng:
            self.send_header('Content-Range', f'bytes {start}-{end}/{size}')
        self.send_header('Accept-Ranges', 'bytes')
        self.end_headers()
        return handle


http.server.ThreadingHTTPServer(('127.0.0.1', int(sys.argv[1])), Handler).serve_forever()
