"""Pipe bridge spawning one ./auction_client C subprocess per browser tab session.

Strict architecture rule: Python NEVER opens a raw TCP socket to auction_server.
All traffic flows through ./auction_client <host> <port> [-v] via stdin/stdout pipe
so Wireshark captures real TCP packets from the C client.
"""

from collections import deque
import queue
import re
import subprocess
import threading
import time
from typing import Any, Deque, Dict, List, Optional, Tuple


_LOG_PREFIX_RE = re.compile(r"^\[[^\]]+\]\s+\[CLIENT\]\s+")


def _sanitize_arg(value: Any) -> str:
    text = "" if value is None else str(value)
    return text.replace("\t", " ").replace("\r", " ").replace("\n", " ")


class _PendingCmd:
    def __init__(self, cmd: str) -> None:
        self.cmd = cmd
        self.items: List[List[str]] = []
        self.done = threading.Event()
        self.result: Optional[Dict[str, Any]] = None


class ClientSession:
    def __init__(
        self,
        session_id: str,
        client_bin: str,
        host: str,
        port: int,
        verbose: bool = True,
    ) -> None:
        self.session_id = session_id
        self.client_bin = client_bin
        self.host = host
        self.port = port
        self.verbose = verbose

        cmd_argv = [client_bin, host, str(port)]
        if verbose:
            cmd_argv.append("-v")

        self.proc = subprocess.Popen(
            cmd_argv,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )

        self._lock = threading.Lock()
        self._cmd_lock = threading.Lock()
        self._ready = threading.Event()
        self._connected = False
        self._closed = False
        self._last_error = ""
        self._pending: Optional[_PendingCmd] = None
        self._subscribers: List["queue.Queue[Optional[Dict[str, Any]]]"] = []
        self._backlog: Deque[Dict[str, Any]] = deque(maxlen=80)
        self._seq = 0
        self.log_path = ""

        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stdout_thread = threading.Thread(target=self._read_stdout, daemon=True)
        self._stderr_thread.start()
        self._stdout_thread.start()

    @property
    def is_connected(self) -> bool:
        with self._lock:
            return self._connected and not self._closed and self.proc.poll() is None

    def wait_ready(self, timeout: float = 6.5) -> Tuple[bool, str]:
        signaled = self._ready.wait(timeout=timeout)
        with self._lock:
            if self._connected and self.proc.poll() is None:
                return True, ""
            if self._last_error:
                return False, self._last_error
        if not signaled:
            return False, "Hết thời gian chờ phản hồi từ tiến trình auction_client"
        return False, "Không thể kết nối tới máy chủ đấu giá"

    def _publish(self, payload: Dict[str, Any]) -> None:
        with self._lock:
            self._seq += 1
            evt = dict(payload)
            evt["seq"] = self._seq
            self._backlog.append(evt)
            subs = list(self._subscribers)
        for q in subs:
            try:
                q.put_nowait(evt)
            except queue.Full:
                pass

    def subscribe(
        self,
        last_event_id: int = 0,
    ) -> Tuple["queue.Queue[Optional[Dict[str, Any]]]", List[Dict[str, Any]]]:
        q: "queue.Queue[Optional[Dict[str, Any]]]" = queue.Queue(maxsize=256)
        with self._lock:
            backlog = [e for e in self._backlog if int(e.get("seq", 0)) > last_event_id]
            if not self._closed:
                self._subscribers.append(q)
            else:
                q.put_nowait(None)
        return q, backlog

    def unsubscribe(self, q: "queue.Queue[Optional[Dict[str, Any]]]") -> None:
        with self._lock:
            if q in self._subscribers:
                self._subscribers.remove(q)

    def _read_stderr(self) -> None:
        assert self.proc.stderr is not None
        try:
            for raw in self.proc.stderr:
                line = raw.rstrip("\r\n")
                if not line:
                    continue
                clean = _LOG_PREFIX_RE.sub("", line)
                if clean.startswith("connected "):
                    match = re.search(r"\blog=(\S+)", clean)
                    if match:
                        self.log_path = match.group(1)
                    with self._lock:
                        self._connected = True
                    self._ready.set()
                elif (
                    clean.startswith("ERR:")
                    or clean.startswith("Error:")
                    or clean.startswith("Usage:")
                ):
                    with self._lock:
                        self._last_error = clean
                    if not self._ready.is_set():
                        self._publish({"type": "client_err", "message": clean})
                elif clean.startswith("disconnected"):
                    with self._lock:
                        if not self._last_error:
                            self._last_error = "Máy chủ đã đóng kết nối"
        except ValueError:
            pass
        finally:
            self._ready.set()

    def _read_stdout(self) -> None:
        assert self.proc.stdout is not None
        try:
            for raw in self.proc.stdout:
                line = raw.rstrip("\r\n")
                if not line:
                    continue
                if line == "PONG":
                    continue
                parts = line.split("\t")
                head = parts[0]

                if head == "EVT":
                    self._publish(
                        {
                            "type": "evt",
                            "event": parts[1] if len(parts) > 1 else "",
                            "fields": parts[2:],
                            "raw": line,
                            "ts": int(time.time() * 1000),
                        }
                    )
                elif head == "ITEM":
                    with self._lock:
                        pend = self._pending
                        if pend is not None:
                            pend.items.append(parts[2:])
                elif head == "OK":
                    with self._lock:
                        pend = self._pending
                        self._pending = None
                    if pend is not None:
                        pend.result = {
                            "ok": True,
                            "cmd": parts[1] if len(parts) > 1 else pend.cmd,
                            "code": 200,
                            "message": "",
                            "fields": parts[2:],
                            "items": pend.items,
                            "raw": line,
                        }
                        pend.done.set()
                elif head == "ERR":
                    code_val = 500
                    if len(parts) > 2:
                        try:
                            code_val = int(parts[2])
                        except ValueError:
                            code_val = 500
                    msg = parts[3] if len(parts) > 3 else "Lỗi không xác định"
                    with self._lock:
                        pend = self._pending
                        self._pending = None
                    if pend is not None:
                        pend.result = {
                            "ok": False,
                            "cmd": parts[1] if len(parts) > 1 else pend.cmd,
                            "code": code_val,
                            "message": msg,
                            "fields": parts[2:],
                            "items": pend.items,
                            "raw": line,
                        }
                        pend.done.set()
        except ValueError:
            pass
        finally:
            self._handle_eof()

    def _handle_eof(self) -> None:
        rc = self.proc.poll()
        with self._lock:
            was_connected = self._connected
            self._connected = False
            pend = self._pending
            self._pending = None
            err_msg = self._last_error or "Mất kết nối tới máy chủ"
            subs = list(self._subscribers)
        if pend is not None:
            pend.result = {
                "ok": False,
                "cmd": pend.cmd,
                "code": 503,
                "message": err_msg,
                "fields": [],
                "items": pend.items,
                "raw": "",
            }
            pend.done.set()
        self._ready.set()
        if was_connected:
            with self._lock:
                self._seq += 1
                disc = {
                    "type": "disconnected",
                    "returncode": rc,
                    "message": err_msg,
                    "ts": int(time.time() * 1000),
                    "seq": self._seq,
                }
                self._backlog.append(disc)
            for q in subs:
                try:
                    q.put_nowait(disc)
                except queue.Full:
                    pass
        for q in subs:
            try:
                q.put_nowait(None)
            except queue.Full:
                pass

    def send_cmd(
        self,
        cmd: str,
        args: Optional[List[Any]] = None,
        timeout: float = 10.0,
    ) -> Dict[str, Any]:
        cmd_clean = _sanitize_arg(cmd).strip().upper()
        if not cmd_clean:
            return {
                "ok": False,
                "cmd": "",
                "code": 400,
                "message": "Tên lệnh rỗng",
                "fields": [],
                "items": [],
                "raw": "",
            }
        safe_args = [_sanitize_arg(a) for a in (args or [])]
        wire_line = "\t".join([cmd_clean] + safe_args) + "\n"

        with self._cmd_lock:
            if not self.is_connected:
                return {
                    "ok": False,
                    "cmd": cmd_clean,
                    "code": 503,
                    "message": "Chưa kết nối tới máy chủ",
                    "fields": [],
                    "items": [],
                    "raw": "",
                }
            pend = _PendingCmd(cmd_clean)
            with self._lock:
                self._pending = pend
            try:
                assert self.proc.stdin is not None
                self.proc.stdin.write(wire_line)
                self.proc.stdin.flush()
            except (BrokenPipeError, OSError, ValueError):
                with self._lock:
                    if self._pending is pend:
                        self._pending = None
                return {
                    "ok": False,
                    "cmd": cmd_clean,
                    "code": 503,
                    "message": "Không thể gửi lệnh tới auction_client",
                    "fields": [],
                    "items": [],
                    "raw": "",
                }

            if not pend.done.wait(timeout=timeout):
                with self._lock:
                    if self._pending is pend:
                        self._pending = None
                return {
                    "ok": False,
                    "cmd": cmd_clean,
                    "code": 504,
                    "message": "Hết thời gian chờ phản hồi từ máy chủ",
                    "fields": [],
                    "items": pend.items,
                    "raw": "",
                }
            assert pend.result is not None
            return pend.result

    def close(self) -> None:
        with self._lock:
            if self._closed:
                return
            self._closed = True
            self._connected = False
            subs = list(self._subscribers)
        try:
            if self.proc.stdin and not self.proc.stdin.closed:
                self.proc.stdin.close()
        except OSError:
            pass
        if self.proc.poll() is None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                try:
                    self.proc.wait(timeout=1.0)
                except subprocess.TimeoutExpired:
                    pass
            except OSError:
                pass
        for q in subs:
            try:
                q.put_nowait(None)
            except queue.Full:
                pass
        self._ready.set()


class SessionManager:
    def __init__(self, client_bin: str) -> None:
        self.client_bin = client_bin
        self._lock = threading.Lock()
        self._sessions: Dict[str, ClientSession] = {}

    def create(self, session_id: str, host: str, port: int, verbose: bool = True) -> Tuple[Optional[ClientSession], str]:
        sess = ClientSession(session_id, self.client_bin, host, port, verbose=verbose)
        ok, err = sess.wait_ready(timeout=6.5)
        if not ok:
            sess.close()
            return None, err
        with self._lock:
            self._sessions[session_id] = sess
        return sess, ""

    def get(self, session_id: str) -> Optional[ClientSession]:
        with self._lock:
            return self._sessions.get(session_id)

    def remove(self, session_id: str) -> None:
        with self._lock:
            sess = self._sessions.pop(session_id, None)
        if sess is not None:
            sess.close()

    def close_all(self) -> None:
        with self._lock:
            sessions = list(self._sessions.values())
            self._sessions.clear()
        for sess in sessions:
            sess.close()
