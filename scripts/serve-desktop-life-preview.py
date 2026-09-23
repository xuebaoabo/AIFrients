"""Serve local preview files with byte ranges so browser video seeking works."""
from __future__ import annotations

import argparse
import email.utils
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_ROOT = ROOT / "output/character-resources/desktop_life_pilot_v1"


def byte_range(value, size):
    """Return inclusive bounds; ignore malformed/unsupported ranges per HTTP."""
    match = re.fullmatch(r"bytes=(\d*)-(\d*)", value.strip())
    if not match or not any(match.groups()):
        return None
    start_text, end_text = match.groups()
    if start_text:
        start = int(start_text)
        end = int(end_text) if end_text else size - 1
        if end_text and end < start:
            return None
        if start >= size:
            raise ValueError("Range starts beyond the file")
        return start, min(end, size - 1)
    suffix = int(end_text)
    if size == 0 or suffix == 0:
        raise ValueError("Range contains no bytes")
    return max(0, size - suffix), size - 1


class PreviewHandler(SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def send_head(self):
        self.remaining_bytes = None
        root = Path(self.directory).resolve()
        path = Path(self.translate_path(self.path)).resolve()
        if not path.is_relative_to(root):
            self.send_error(403, "Path is outside the preview root")
            return None
        if path.is_dir():
            if not self.path.split("?", 1)[0].endswith("/"):
                location, separator, query = self.path.partition("?")
                self.send_response(301)
                self.send_header("Location", location + "/" + (separator + query if separator else ""))
                self.send_header("Content-Length", "0")
                self.end_headers()
                return None
            path = (path / "index.html").resolve()
        if not path.is_relative_to(root) or not path.is_file():
            self.send_error(404, "Preview file not found")
            return None
        try:
            source = path.open("rb")
        except OSError:
            self.send_error(404, "Preview file not found")
            return None
        try:
            stat = os.fstat(source.fileno())
            selected = None
            requested_range = self.headers.get("Range")
            if_range = self.headers.get("If-Range")
            if requested_range and if_range:
                try:
                    cached_time = email.utils.parsedate_to_datetime(if_range).timestamp()
                    if int(stat.st_mtime) > int(cached_time):
                        requested_range = None
                except (TypeError, ValueError, OverflowError):
                    # ETags are not emitted here, so an ETag condition cannot match.
                    requested_range = None
            if requested_range:
                try:
                    selected = byte_range(requested_range, stat.st_size)
                except ValueError:
                    self.send_response(416)
                    self.send_header("Accept-Ranges", "bytes")
                    self.send_header("Content-Range", f"bytes */{stat.st_size}")
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    source.close()
                    return None
            start, end = selected if selected is not None else (0, stat.st_size - 1)
            length = max(0, end - start + 1)
            source.seek(start)
            self.remaining_bytes = length
            self.send_response(206 if selected is not None else 200)
            self.send_header("Content-Type", self.guess_type(str(path)))
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(length))
            self.send_header("Last-Modified", self.date_time_string(stat.st_mtime))
            if selected is not None:
                self.send_header("Content-Range", f"bytes {start}-{end}/{stat.st_size}")
            self.end_headers()
            return source
        except Exception:
            source.close()
            raise

    def copyfile(self, source, output):
        remaining = self.remaining_bytes
        while remaining:
            chunk = source.read(min(256 * 1024, remaining))
            if not chunk:
                break
            try:
                output.write(chunk)
            except (BrokenPipeError, ConnectionResetError):
                break  # Browsers cancel an old range when the user seeks again.
            remaining -= len(chunk)


def preview_root(path):
    path = path.resolve()
    if not path.is_dir() or not any(path.is_relative_to((ROOT / parent).resolve()) for parent in ("output", "build")):
        raise ValueError("Serve an existing directory inside this project's output/ or build/")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=DEFAULT_ROOT)
    parser.add_argument("--port", type=int, default=8176)
    args = parser.parse_args()
    try:
        directory = preview_root(args.root)
        if not 1 <= args.port <= 65535:
            raise ValueError("Port must be between 1 and 65535")
    except ValueError as error:
        parser.error(str(error))
    handler = partial(PreviewHandler, directory=str(directory))
    with ThreadingHTTPServer(("127.0.0.1", args.port), handler) as server:
        print(f"Desktop-life preview: http://127.0.0.1:{args.port}/", flush=True)
        print(f"Files: {directory}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
