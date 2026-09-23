"""Exercise HTTP ranges on a temporary file and an ephemeral loopback port."""
from functools import partial
import http.client
import importlib.util
from pathlib import Path
import tempfile
import threading
import unittest


SPEC = importlib.util.spec_from_file_location(
    "desktop_preview_server", Path(__file__).resolve().parents[1] / "serve-desktop-life-preview.py")
SERVER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(SERVER)


class QuietHandler(SERVER.PreviewHandler):
    def log_message(self, *_):
        pass


class RangeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.root = Path(cls.temporary.name)
        cls.payload = b"0123456789abcdefghijklmnopqrstuvwxyz"
        (cls.root / "clip.mp4").write_bytes(cls.payload)
        (cls.root / "empty.mp4").write_bytes(b"")
        (cls.root / "index.html").write_text("fixture", encoding="utf-8")
        cls.server = SERVER.ThreadingHTTPServer(("127.0.0.1", 0), partial(QuietHandler, directory=str(cls.root)))
        cls.thread = threading.Thread(target=cls.server.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown()
        cls.server.server_close()
        cls.thread.join(timeout=5)
        cls.temporary.cleanup()

    def request(self, method="GET", path="/clip.mp4", headers=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=5)
        try:
            connection.request(method, path, headers=headers or {})
            response = connection.getresponse()
            return response.status, dict(response.getheaders()), response.read()
        finally:
            connection.close()

    def test_full_get_and_head(self):
        for method in ("GET", "HEAD"):
            status, headers, body = self.request(method)
            self.assertEqual(status, 200)
            self.assertEqual(headers["Accept-Ranges"], "bytes")
            self.assertEqual(headers["Cache-Control"], "no-store")
            self.assertEqual(headers["Content-Length"], str(len(self.payload)))
            self.assertEqual(headers["Content-Type"], "video/mp4")
            self.assertEqual(body, self.payload if method == "GET" else b"")

    def test_closed_open_suffix_and_clamped_ranges(self):
        for value, start, end in (("bytes=3-7", 3, 7), ("bytes=30-", 30, 35),
                                  ("bytes=-5", 31, 35), ("bytes=30-999", 30, 35),
                                  ("bytes=-999", 0, 35)):
            with self.subTest(value=value):
                status, headers, body = self.request(headers={"Range": value})
                self.assertEqual(status, 206)
                self.assertEqual(headers["Content-Range"], f"bytes {start}-{end}/{len(self.payload)}")
                self.assertEqual(headers["Content-Length"], str(end - start + 1))
                self.assertEqual(body, self.payload[start:end + 1])

    def test_unsatisfiable_and_empty_ranges(self):
        for path, value, size in (("/clip.mp4", "bytes=36-", 36),
                                  ("/clip.mp4", "bytes=-0", 36), ("/empty.mp4", "bytes=0-", 0)):
            status, headers, body = self.request(path=path, headers={"Range": value})
            self.assertEqual(status, 416)
            self.assertEqual(headers["Content-Range"], f"bytes */{size}")
            self.assertEqual(headers["Content-Length"], "0")
            self.assertEqual(body, b"")

    def test_multi_range_and_unmatched_if_range_return_full_file(self):
        for headers in ({"Range": "bytes=0-1,3-4"}, {"Range": "bytes=3-7", "If-Range": '"unknown"'}):
            status, _, body = self.request(headers=headers)
            self.assertEqual(status, 200)
            self.assertEqual(body, self.payload)


if __name__ == "__main__":
    unittest.main()
