#!/usr/bin/env python3
"""Local HTTP + SSE server for the Group 11 Auction System Web GUI.

Uses ONLY Python standard library modules. Each browser tab session spawns its
own ./auction_client C subprocess via gui/bridge.py.
"""

import argparse
import atexit
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
import queue
import signal
import sys
from typing import Any, Dict, Optional
from urllib.parse import parse_qs, urlparse
import uuid

GUI_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(GUI_DIR)
STATIC_DIR = os.path.join(GUI_DIR, "static")
ASSETS_DIR = os.path.join(REPO_ROOT, "assets")

if GUI_DIR not in sys.path:
    sys.path.insert(0, GUI_DIR)

from bridge import SessionManager  # noqa: E402


mimetypes.add_type("image/svg+xml", ".svg")
mimetypes.add_type("application/javascript", ".js")
mimetypes.add_type("text/css", ".css")


def _safe_join(base_dir: str, rel_path: str) -> Optional[str]:
    cleaned = rel_path.lstrip("/").replace("\\", "/")
    if not cleaned or "\x00" in cleaned:
        return None
    base_real = os.path.realpath(base_dir)
    target = os.path.realpath(os.path.join(base_real, cleaned))
    if os.path.commonpath([base_real, target]) != base_real:
        return None
    if not os.path.isfile(target):
        return None
    return target


def _list_assets() -> list:
    if not os.path.isdir(ASSETS_DIR):
        return []
    items = []
    for name in sorted(os.listdir(ASSETS_DIR)):
        if name.startswith("."):
            continue
        full = os.path.join(ASSETS_DIR, name)
        if os.path.isfile(full):
            items.append(f"assets/{name}")
    return items


class AuctionHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, server_address, handler_cls, manager: SessionManager) -> None:
        super().__init__(server_address, handler_cls)
        self.manager = manager


class AuctionHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format: str, *args: Any) -> None:
        # Suppress noisy per-request logs; print startup/errors explicitly.
        return

    def _send_json(self, status: int, data: Dict[str, Any]) -> None:
        body = json.dumps(data, ensure_ascii=False).encode("utf-8")
        try:
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def _send_file(self, path: str, content_type: Optional[str] = None) -> None:
        if content_type is None:
            content_type, _ = mimetypes.guess_type(path)
            if not content_type:
                content_type = "application/octet-stream"
        if content_type.startswith("text/") or content_type == "application/javascript":
            content_type = f"{content_type}; charset=utf-8"
        with open(path, "rb") as f:
            body = f.read()
        try:
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def _read_json(self) -> Optional[Dict[str, Any]]:
        try:
            length = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return None
        if length <= 0 or length > 1024 * 1024:
            return {}
        raw = self.rfile.read(length)
        try:
            obj = json.loads(raw.decode("utf-8"))
            return obj if isinstance(obj, dict) else None
        except (UnicodeDecodeError, json.JSONDecodeError):
            return None

    def do_GET(self) -> None:
        parsed = urlparse(self.path)
        path = parsed.path

        if path == "/" or path == "/index.html":
            index_file = os.path.join(STATIC_DIR, "index.html")
            if not os.path.isfile(index_file):
                self._send_json(404, {"ok": False, "error": "index.html not found"})
                return
            self._send_file(index_file, "text/html")
            return

        if path.startswith("/static/"):
            target = _safe_join(STATIC_DIR, path[len("/static/"):])
            if not target:
                self._send_json(404, {"ok": False, "error": "Not found"})
                return
            self._send_file(target)
            return

        if path.startswith("/assets/"):
            target = _safe_join(ASSETS_DIR, path[len("/assets/"):])
            if not target:
                self._send_json(404, {"ok": False, "error": "Asset not found"})
                return
            self._send_file(target)
            return

        if path == "/api/defaults":
            mgr: SessionManager = self.server.manager  # type: ignore[attr-defined]
            self._send_json(
                200,
                {
                    "ok": True,
                    "default_host": "127.0.0.1",
                    "default_port": 5500,
                    "client_bin": mgr.client_bin,
                    "client_exists": os.path.isfile(mgr.client_bin) and os.access(mgr.client_bin, os.X_OK),
                    "assets": _list_assets(),
                },
            )
            return

        if path == "/api/events":
            self._handle_sse(parse_qs(parsed.query))
            return

        self._send_json(404, {"ok": False, "error": "Route not found"})

    def do_POST(self) -> None:
        parsed = urlparse(self.path)
        path = parsed.path
        mgr: SessionManager = self.server.manager  # type: ignore[attr-defined]

        if path == "/api/connect":
            body = self._read_json()
            if body is None:
                self._send_json(400, {"ok": False, "error": "JSON không hợp lệ"})
                return
            host = str(body.get("host", "127.0.0.1")).strip()
            verbose = bool(body.get("verbose", True))
            try:
                port = int(body.get("port", 5500))
            except (TypeError, ValueError):
                self._send_json(400, {"ok": False, "error": "Port phải là số nguyên 1..65535"})
                return
            if not host:
                self._send_json(400, {"ok": False, "error": "Vui lòng nhập Host / IP máy chủ"})
                return
            if port < 1 or port > 65535:
                self._send_json(400, {"ok": False, "error": "Port phải nằm trong khoảng 1..65535"})
                return
            if not (os.path.isfile(mgr.client_bin) and os.access(mgr.client_bin, os.X_OK)):
                self._send_json(
                    500,
                    {
                        "ok": False,
                        "error": f"Không tìm thấy binary thực thi: {mgr.client_bin}. Hãy chạy `make demo` trước.",
                    },
                )
                return

            old_sid = str(body.get("old_session_id", "")).strip()
            if old_sid:
                mgr.remove(old_sid)

            sid = uuid.uuid4().hex
            sess, err = mgr.create(sid, host, port, verbose=verbose)
            if sess is None:
                self._send_json(502, {"ok": False, "error": err or "Kết nối thất bại"})
                return
            self._send_json(
                200,
                {
                    "ok": True,
                    "session_id": sid,
                    "host": host,
                    "port": port,
                    "log_path": sess.log_path,
                },
            )
            return

        if path == "/api/disconnect":
            body = self._read_json() or {}
            sid = str(body.get("session_id", "")).strip()
            if sid:
                mgr.remove(sid)
            self._send_json(200, {"ok": True})
            return

        if path == "/api/cmd":
            body = self._read_json()
            if body is None:
                self._send_json(400, {"ok": False, "code": 400, "message": "JSON không hợp lệ"})
                return
            sid = str(body.get("session_id", "")).strip()
            cmd = str(body.get("cmd", "")).strip()
            args = body.get("args", [])
            if not isinstance(args, list):
                self._send_json(400, {"ok": False, "code": 400, "message": "args phải là mảng"})
                return
            sess = mgr.get(sid)
            if sess is None:
                self._send_json(
                    503,
                    {"ok": False, "cmd": cmd, "code": 503, "message": "Phiên kết nối không tồn tại hoặc đã đóng"},
                )
                return
            res = sess.send_cmd(cmd, args)
            self._send_json(200, res)
            return

        self._send_json(404, {"ok": False, "error": "Route not found"})

    def _handle_sse(self, qs: Dict[str, list]) -> None:
        sid = (qs.get("session_id") or [""])[0].strip()
        mgr: SessionManager = self.server.manager  # type: ignore[attr-defined]
        sess = mgr.get(sid)
        if sess is None:
            self._send_json(404, {"ok": False, "error": "Session not found"})
            return

        last_raw = (self.headers.get("Last-Event-ID") or "").strip()
        try:
            last_id = int(last_raw) if last_raw else 0
        except ValueError:
            last_id = 0

        sub_q, backlog = sess.subscribe(last_event_id=last_id)
        try:
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", "text/event-stream; charset=utf-8")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "keep-alive")
            self.send_header("X-Accel-Buffering", "no")
            self.end_headers()

            self.wfile.write(b": connected\n\n")
            self.wfile.flush()

            def _format_sse(evt_obj: Dict[str, Any]) -> bytes:
                seq = evt_obj.get("seq")
                prefix = f"id: {seq}\n" if seq is not None else ""
                return f"{prefix}data: {json.dumps(evt_obj, ensure_ascii=False)}\n\n".encode("utf-8")

            for evt in backlog:
                self.wfile.write(_format_sse(evt))
            self.wfile.flush()

            while True:
                try:
                    item = sub_q.get(timeout=15.0)
                except queue.Empty:
                    self.wfile.write(b": keepalive\n\n")
                    self.wfile.flush()
                    continue
                if item is None:
                    break
                self.wfile.write(_format_sse(item))
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        finally:
            sess.unsubscribe(sub_q)


def main() -> int:
    parser = argparse.ArgumentParser(description="Local Web GUI server for Group 11 Auction System")
    parser.add_argument("--host", default="127.0.0.1", help="Bind host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=8080, help="Bind port (default: 8080)")
    parser.add_argument(
        "--client-bin",
        default=os.path.join(REPO_ROOT, "auction_client"),
        help="Path to ./auction_client binary",
    )
    args = parser.parse_args()

    client_bin = os.path.abspath(args.client_bin)
    manager = SessionManager(client_bin)
    atexit.register(manager.close_all)

    server = AuctionHTTPServer((args.host, args.port), AuctionHandler, manager)

    def _shutdown(signum: int, _frame: Any) -> None:
        print(f"\n[GUI] Nhận tín hiệu {signum}, đang đóng các tiến trình auction_client...", flush=True)
        manager.close_all()
        server.server_close()
        sys.exit(0)

    signal.signal(signal.SIGINT, _shutdown)
    signal.signal(signal.SIGTERM, _shutdown)

    print(f"[GUI] Web GUI chạy tại: http://{args.host}:{args.port}", flush=True)
    print(f"[GUI] Client binary:    {client_bin}", flush=True)
    if not (os.path.isfile(client_bin) and os.access(client_bin, os.X_OK)):
        print("[GUI] CẢNH BÁO: Chưa có ./auction_client! Hãy chạy `make demo` trước khi kết nối.", flush=True)
    print("[GUI] Nhấn Ctrl+C để dừng.", flush=True)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        manager.close_all()
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
