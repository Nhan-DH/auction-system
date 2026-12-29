#!/usr/bin/env python3
"""@file test_client_lobby.py
@author Trịnh Đức Trung (20235854)
@brief Bộ kiểm thử tự động không cần GUI (headless CLI) cho toàn bộ chức năng của `client.c` và `lobby.c`.
@details
Gồm 2 nhóm kiểm thử tách biệt:
- Nhóm A (`client.c`): tham số CLI, `localhost`/IPv4, mã thoát (0/1/2), ghép gói TCP bị cắt/dính,
  nuốt `PONG`, làm sạch `\\r` giữ `\\t`, che mật khẩu `pass=***`, xử lý tín hiệu `SIGINT`/`SIGTERM`,
  và tùy chọn `--slow` kiểm tra chu kỳ `PING` (10s) & timeout im lặng (30s).
- Nhóm B (`lobby.c`): kiểm soát đăng nhập & phân quyền vai trò cho 7 lệnh, validate `CREATE`
  (toàn bộ biên `400`/`409` và làm tròn cọc half-up), `LIST` (13 cột), `DETAIL` (18 cột),
  `DEPOSIT` & hàm quyền `can_bid`, `CANCEL` + hoàn cọc + tái đấu giá mã sản phẩm,
  `tick_lobby()` (`EVT\\tREMIND` chỉ gửi `ROLE_USER`, tự mở phiên không phát `EVT\\tOPENED`),
  `HISTORY` (User) và `LOG` (chỉ Admin).

Chạy nhanh (~4s):
    make demo && python3 tests/test_client_lobby.py
Chạy đầy đủ cả test heartbeat 10s + idle timeout 30s (~45s):
    make demo && python3 tests/test_client_lobby.py --slow
"""

import os
import queue
import signal
import socket
import subprocess
import sys
import threading
import time

DB_PATH = "data/test_client_lobby.db"
CLIENT_BIN = "./auction_client"
SERVER_BIN = "./auction_server"


def free_port() -> int:
    """@brief Xin hệ điều hành cấp một cổng TCP loopback đang rảnh."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def cleanup_db():
    """@brief Dọn cơ sở dữ liệu SQLite kiểm thử tạm cùng các tệp `-wal`, `-shm`, `-journal`."""
    for suffix in ("", "-wal", "-shm", "-journal"):
        p = DB_PATH + suffix
        if os.path.exists(p):
            os.remove(p)


class ClientProc:
    """@brief Lớp bao bọc tiến trình `./auction_client` phục vụ test qua pipe `stdin`/`stdout`/`stderr`."""

    def __init__(self, host: str, port: int, verbose: bool = True):
        cmd = [CLIENT_BIN, host, str(port)]
        if verbose:
            cmd.append("-v")
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        self.q: "queue.Queue[str]" = queue.Queue()
        self.pending_events = []
        self.stderr_lines = []
        threading.Thread(target=self._read_out, daemon=True).start()
        threading.Thread(target=self._read_err, daemon=True).start()

    def _read_out(self):
        assert self.proc.stdout is not None
        for line in self.proc.stdout:
            self.q.put(line.rstrip("\r\n"))

    def _read_err(self):
        assert self.proc.stderr is not None
        for line in self.proc.stderr:
            self.stderr_lines.append(line.rstrip("\r\n"))

    def send(self, line: str):
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def recv(self, timeout: float = 5.0) -> str:
        return self.q.get(timeout=timeout)

    def recv_expect(self, prefix: str, timeout: float = 5.0) -> str:
        for i, ev in enumerate(self.pending_events):
            if ev.startswith(prefix):
                return self.pending_events.pop(i)
        deadline = time.monotonic() + timeout
        seen = []
        while True:
            rem = max(0.05, deadline - time.monotonic())
            line = self.recv(timeout=rem)
            assert line != "PONG", "auction_client leaked PONG to stdout!"
            if line.startswith(prefix):
                return line
            if line.startswith("EVT\t"):
                self.pending_events.append(line)
            else:
                seen.append(line)
            if time.monotonic() >= deadline:
                raise AssertionError(
                    f"Timeout waiting for {prefix!r}; seen={seen} pending={self.pending_events}"
                )

    def cmd_list(self, cmd: str, item_prefix: str, ok_prefix: str, timeout: float = 5.0):
        self.send(cmd)
        items = []
        deadline = time.monotonic() + timeout
        while True:
            rem = max(0.05, deadline - time.monotonic())
            line = self.recv(timeout=rem)
            assert line != "PONG", "auction_client leaked PONG to stdout!"
            if line.startswith(item_prefix):
                items.append(line)
            elif line.startswith(ok_prefix):
                return items, line
            elif line.startswith("EVT\t"):
                self.pending_events.append(line)
            else:
                raise AssertionError(f"Unexpected line for {cmd!r}: {line!r}")

    def has_event(self, prefix: str, wait_sec: float = 0.35) -> bool:
        if any(ev.startswith(prefix) for ev in self.pending_events):
            return True
        deadline = time.monotonic() + wait_sec
        while time.monotonic() < deadline:
            try:
                line = self.q.get(timeout=max(0.02, deadline - time.monotonic()))
                if line.startswith("EVT\t"):
                    self.pending_events.append(line)
                if line.startswith(prefix):
                    return True
            except queue.Empty:
                break
        return False

    def close(self) -> int:
        if self.proc.stdin and not self.proc.stdin.closed:
            self.proc.stdin.close()
        return self.proc.wait(timeout=5)


def make_mock_server():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    return srv, srv.getsockname()[1]


# ==============================================================================
# NHÓM A — KIỂM THỬ CHỨC NĂNG CỦA src/client/client.c
# ==============================================================================

def test_client_cli_args():
    """@brief Kiểm tra các trường hợp tham số dòng lệnh và địa chỉ/cổng không hợp lệ đều thoát mã 1."""
    closed_port = free_port()
    bad_cases = [
        [],
        ["127.0.0.1"],
        ["127.0.0.1", "5500", "-v", "extra"],
        ["127.0.0.1", "0"],
        ["127.0.0.1", "65536"],
        ["127.0.0.1", "abc"],
        ["127.0.0.1", "5500", "-x"],
        ["badhost", "5500"],
        ["127.0.0.1", str(closed_port)],
    ]
    for args in bad_cases:
        t0 = time.monotonic()
        r = subprocess.run(
            [CLIENT_BIN, *args],
            stdin=subprocess.DEVNULL,
            capture_output=True,
            text=True,
            timeout=5,
        )
        dt = time.monotonic() - t0
        assert r.returncode == 1, f"Expected rc=1 for {args}, got {r.returncode} stderr={r.stderr!r}"
        assert dt < 3.0, f"CLI case {args} took too long: {dt:.2f}s"
    print("[PASS] A1. client CLI args, badhost & refused port -> exit code 1")


def test_client_localhost_and_ipv4():
    """@brief Kiểm tra kết nối bằng cả `127.0.0.1` và `localhost`, mã thoát 0 (EOF) và 2 (server đóng)."""
    srv, port = make_mock_server()
    try:
        for host in ("127.0.0.1", "localhost"):
            cli = ClientProc(host, port, verbose=True)
            conn, _ = srv.accept()
            conn.sendall(b"OK\tHELLO\t1\n")
            assert cli.recv(timeout=3.0) == "OK\tHELLO\t1"
            assert cli.close() == 0
            assert any("ip=127.0.0.1" in ln for ln in cli.stderr_lines), cli.stderr_lines
            conn.close()

        cli_drop = ClientProc("127.0.0.1", port, verbose=False)
        conn2, _ = srv.accept()
        conn2.close()
        assert cli_drop.proc.wait(timeout=5) == 2
        assert cli_drop.q.empty(), "Unexpected stdout output on server close"
    finally:
        srv.close()
    print("[PASS] A2. client localhost/IPv4 connect, stdin EOF (rc=0) & server drop (rc=2)")


def test_client_framing_and_pong():
    """@brief Kiểm tra ghép dòng TCP khi gói bị cắt mảnh, dính nhiều dòng và nuốt `PONG`."""
    srv, port = make_mock_server()
    try:
        cli = ClientProc("127.0.0.1", port, verbose=True)
        conn, _ = srv.accept()
        # Gửi 1 dòng bị cắt thành 2 mảnh TCP rời nhau
        conn.sendall(b"OK\tPA")
        time.sleep(0.05)
        conn.sendall(b"RTIAL\t1\r\n")
        # Gửi dính nhiều dòng kèm PONG và dòng rỗng
        conn.sendall(b"\nPONG\nOK\tONE\nPONG\nEVT\tTEST\t99\n")

        assert cli.recv(timeout=3.0) == "OK\tPARTIAL\t1"
        assert cli.recv(timeout=3.0) == "OK\tONE"
        assert cli.recv(timeout=3.0) == "EVT\tTEST\t99"
        assert cli.close() == 0
        conn.close()
    finally:
        srv.close()
    print("[PASS] A3. client TCP framing (split + coalesced + CRLF) & PONG swallow")


def test_client_clean_cr_and_password_mask():
    """@brief Kiểm tra đổi `\\r` lẻ giữ `\\t`, che mật khẩu `pass=***` với REGISTER/LOGIN/PASSWD khi `-v`."""
    srv, port = make_mock_server()
    try:
        cli = ClientProc("127.0.0.1", port, verbose=True)
        conn, _ = srv.accept()
        conn.settimeout(3.0)

        cli.send("REGISTER\talice\tSecretReg123\t0911111111\talice@test.com")
        cli.send("LOGIN\talice\tSecretLog456")
        cli.send("PASSWD\tOldPass789\tNewPass000")
        cli.send("LIST\rEXTRA")
        cli.send("   ")  # Dòng rỗng/khoảng trắng phải bị bỏ qua

        received = b""
        while received.count(b"\n") < 4:
            chunk = conn.recv(4096)
            assert chunk, "Mock server saw unexpected EOF"
            received += chunk
        lines = received.decode("utf-8").splitlines()
        assert lines[0] == "REGISTER\talice\tSecretReg123\t0911111111\talice@test.com"
        assert lines[1] == "LOGIN\talice\tSecretLog456"
        assert lines[2] == "PASSWD\tOldPass789\tNewPass000"
        assert lines[3] == "LIST EXTRA" and "\r" not in lines[3], repr(lines[3])

        assert cli.close() == 0
        conn.close()

        stderr_joined = "\n".join(cli.stderr_lines)
        for secret in ("SecretReg123", "SecretLog456", "OldPass789", "NewPass000"):
            assert secret not in stderr_joined, f"Password leaked in stderr: {secret}"
        assert "TX REGISTER pass=***" in stderr_joined, stderr_joined
        assert "TX LOGIN pass=***" in stderr_joined, stderr_joined
        assert "TX PASSWD pass=***" in stderr_joined, stderr_joined
        assert "TX LIST EXTRA" in stderr_joined, stderr_joined
    finally:
        srv.close()
    print("[PASS] A4. client clean_cr (keeps TAB), empty line skip & password masking in -v log")


def test_client_signals_sigint_sigterm():
    """@brief Kiểm tra `SIGINT` và `SIGTERM` dừng tiến trình client sạch sẽ với mã thoát 0."""
    srv, port = make_mock_server()
    try:
        for sig in (signal.SIGINT, signal.SIGTERM):
            cli = ClientProc("127.0.0.1", port, verbose=False)
            conn, _ = srv.accept()
            time.sleep(0.15)
            cli.proc.send_signal(sig)
            rc = cli.proc.wait(timeout=5)
            assert rc == 0, f"Expected rc=0 for {sig.name}, got {rc}"
            conn.close()
    finally:
        srv.close()
    print("[PASS] A5. client graceful shutdown on SIGINT & SIGTERM (rc=0)")


def test_client_heartbeat_and_idle_timeout():
    """@brief (Chậm ~42s, bật với `--slow`) Kiểm tra client tự gửi `PING` mỗi 10s và timeout 30s."""
    srv, port = make_mock_server()
    try:
        # 1. Server trả PONG -> nhận PING mỗi ~10s, kết nối vẫn sống
        cli = ClientProc("127.0.0.1", port, verbose=True)
        conn, _ = srv.accept()
        conn.settimeout(13.0)
        data = conn.recv(1024)
        assert data == b"PING\n", f"Expected PING, got {data!r}"
        conn.sendall(b"PONG\n")
        assert cli.proc.poll() is None, "Client exited even though server replied PONG"
        assert cli.close() == 0
        conn.close()

        # 2. Server im lặng hoàn toàn -> client tự thoát mã 2 sau > 30s
        cli2 = ClientProc("127.0.0.1", port, verbose=False)
        conn2, _ = srv.accept()
        t0 = time.monotonic()
        rc = cli2.proc.wait(timeout=35)
        dt = time.monotonic() - t0
        conn2.close()
        assert rc == 2 and 29.0 <= dt <= 34.0, f"idle timeout rc={rc} dt={dt:.1f}s"
    finally:
        srv.close()
    print("[PASS] A6. client heartbeat PING (10s) & server idle timeout (30s -> rc=2)")


# ==============================================================================
# NHÓM B — KIỂM THỬ CHỨC NĂNG CỦA src/server/lobby.c
# ==============================================================================

def create_str(code, name, image, cond, origin, rules, min_tier, start_ms, start_price, step, buy_price, dep_rate):
    return "\t".join(
        str(x)
        for x in (
            "CREATE", code, name, image, cond, origin, rules,
            min_tier, start_ms, start_price, step, buy_price, dep_rate,
        )
    )


def run_lobby_tests():
    """@brief Chạy toàn bộ các nhóm kiểm thử `src/server/lobby.c` qua `./auction_server` + `./auction_client`."""
    cleanup_db()
    port = free_port()
    srv = subprocess.Popen(
        [SERVER_BIN, str(port), DB_PATH, "-v"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    time.sleep(0.4)
    clients = []
    try:
        guest = ClientProc("127.0.0.1", port)
        admin = ClientProc("127.0.0.1", port)
        alice = ClientProc("127.0.0.1", port)
        bob = ClientProc("127.0.0.1", port)
        charlie = ClientProc("127.0.0.1", port)
        clients.extend([guest, admin, alice, bob, charlie])

        # ---- B1: Chưa đăng nhập & phân quyền vai trò (403) ----
        now_ms = int(time.time() * 1000)
        for raw in (
            create_str("X1", "Item", "", "New", "VN", "", 0, now_ms + 60000, 1000000, 100000, 0, 20),
            "CANCEL\t1",
            "LIST",
            "DETAIL\t1",
            "DEPOSIT\t1",
            "HISTORY",
            "LOG\t1",
        ):
            cmd = raw.split("\t", 1)[0]
            guest.send(raw)
            assert guest.recv_expect(f"ERR\t{cmd}\t403\t"), f"Expected 403 for guest {cmd}"

        admin.send("LOGIN\tadmin\tadmin123")
        assert admin.recv_expect("OK\tLOGIN\t").startswith("OK\tLOGIN\t1\t1\t")
        for ucli, uname, phone, email in (
            (alice, "alice", "0911111111", "alice@test.com"),
            (bob, "bob", "0922222222", "bob@test.com"),
            (charlie, "charlie", "0933333333", "charlie@test.com"),
        ):
            ucli.send(f"REGISTER\t{uname}\tpass123\t{phone}\t{email}")
            assert ucli.recv_expect("OK\tREGISTER\t")
            ucli.send(f"LOGIN\t{uname}\tpass123")
            assert ucli.recv_expect("OK\tLOGIN\t")

        # User không được gọi lệnh Admin
        alice.send(create_str("U1", "Item", "", "New", "VN", "", 0, now_ms + 60000, 1000000, 100000, 0, 20))
        assert alice.recv_expect("ERR\tCREATE\t403\t")
        alice.send("CANCEL\t1")
        assert alice.recv_expect("ERR\tCANCEL\t403\t")
        alice.send("LOG\t1")
        assert alice.recv_expect("ERR\tLOG\t403\t")

        # Admin không được gọi lệnh User
        admin.send("DEPOSIT\t1")
        assert admin.recv_expect("ERR\tDEPOSIT\t403\t")
        admin.send("HISTORY")
        assert admin.recv_expect("ERR\tHISTORY\t403\t")
        print("[PASS] B1. lobby auth & role guards (403 for guest / USER / ADMIN)")

        # ---- B2: Validate CREATE (mọi nhánh 400/409) & làm tròn cọc half-up ----
        future = int(time.time() * 1000) + 120000
        bad_creates = [
            "CREATE\tONLY\tTEN\tCOLS\tNew\tVN\t\t0\t" + str(future) + "\t1000000\t100000",  # thiếu cột
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 0, 20) + "\textra",  # thừa cột
            create_str("C1", "Item", "", "New", "VN", "", -1, future, 1000000, 100000, 0, 20),  # tier < 0
            create_str("C1", "Item", "", "New", "VN", "", 2, future, 1000000, 100000, 0, 20),  # tier > 1
            create_str("C1", "Item", "", "New", "VN", "", 0, now_ms - 5000, 1000000, 100000, 0, 20),  # quá khứ
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 0, 100000, 0, 20),  # start_price=0
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 99999, 0, 20),  # step < 1/10
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 4999999, 20),  # buy < 5x
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 10000001, 20),  # buy > 10x
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 0, 19),  # dep < 20
            create_str("C1", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 0, 31),  # dep > 30
            create_str("", "Item", "", "New", "VN", "", 0, future, 1000000, 100000, 0, 20),  # code rỗng
            create_str("C1", "", "", "New", "VN", "", 0, future, 1000000, 100000, 0, 20),  # name rỗng
            create_str("C1", "Item", "", "", "VN", "", 0, future, 1000000, 100000, 0, 20),  # cond rỗng
            create_str("C1", "Item", "", "New", "", "", 0, future, 1000000, 100000, 0, 20),  # origin rỗng
        ]
        for msg in bad_creates:
            admin.send(msg)
            assert admin.recv_expect("ERR\tCREATE\t400\t"), f"Expected 400 for {msg!r}"

        # Tạo hợp lệ: biên buy_price=5x, dep_rate=25%, làm tròn 1002*25/100=250.5 -> 251
        admin.send(create_str("SP01", "Dong ho", "", "New 99%", "JP", "", 0, future, 1002, 200, 5010, 25))
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t1"
        # Trùng mã SP01 đang hoạt động -> 409
        admin.send(create_str("SP01", "Dup", "", "New", "JP", "", 0, future, 1000, 100, 0, 20))
        assert admin.recv_expect("ERR\tCREATE\t409\t")
        # Biên buy_price=10x, dep_rate=30%, phòng VIP (min_tier=1)
        admin.send(create_str("VIP1", "Nhan", "assets/v.svg", "New", "FR", "Khong hoan", 1, future, 2000, 200, 20000, 30))
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t2"
        # Biên buy_price=0, dep_rate=20%
        admin.send(create_str("NOBY", "Binh gom", "", "Tot", "VN", "", 0, future, 1000, 100, 0, 20))
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t3"
        print("[PASS] B2. lobby CREATE validation (15x 400 + 409 dup + boundary 5x/10x/0, 20%/30%, half-up 251)")

        # ---- B3: LIST (13 cột) & DETAIL (18 cột) ----
        alice.send("LIST\textra")
        assert alice.recv_expect("ERR\tLIST\t400\t")
        items, ok_list = alice.cmd_list("LIST", "ITEM\tLIST\t", "OK\tLIST\t")
        assert ok_list == "OK\tLIST\t3" and len(items) == 3
        cols0 = items[0].split("\t")
        # [ITEM, LIST, sid, code, name, min_tier, status, result, start_ms, end_ms, start_price, price, deposit, winner, server_time_ms]
        assert len(cols0) == 15, cols0
        assert cols0[2] == "1" and cols0[9] == "0" and cols0[12] == "251" and int(cols0[14]) > 10**12

        for bad_det in ("DETAIL", "DETAIL\t0", "DETAIL\tabc", "DETAIL\t1\t2"):
            alice.send(bad_det)
            assert alice.recv_expect("ERR\tDETAIL\t400\t"), f"Expected 400 for {bad_det}"
        alice.send("DETAIL\t9999")
        assert alice.recv_expect("ERR\tDETAIL\t404\t")
        alice.send("DETAIL\t1")
        det1 = alice.recv_expect("OK\tDETAIL\t1\t").split("\t")
        # [OK, DETAIL, 18 payload cols]
        assert len(det1) == 20 and det1[18] == "0", f"Expected 20 fields and dep_status=0: {det1}"
        print("[PASS] B3. lobby LIST (13 payload cols, end_ms=0) & DETAIL (18 payload cols, 400/404)")

        # ---- B4: DEPOSIT + CANCEL + hoàn cọc + tái đấu giá ----
        for bad_dep in ("DEPOSIT", "DEPOSIT\t0", "DEPOSIT\txyz", "DEPOSIT\t1\t2"):
            alice.send(bad_dep)
            assert alice.recv_expect("ERR\tDEPOSIT\t400\t")
        alice.send("DEPOSIT\t9999")
        assert alice.recv_expect("ERR\tDEPOSIT\t404\t")
        alice.send("DEPOSIT\t2")  # VIP1
        assert alice.recv_expect("ERR\tDEPOSIT\t403\t")
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("OK\tDEPOSIT\t1\t251")
        alice.send("DEPOSIT\t1")  # Nộp trùng
        assert alice.recv_expect("ERR\tDEPOSIT\t409\t")
        bob.send("DEPOSIT\t1")
        assert bob.recv_expect("OK\tDEPOSIT\t1\t251")

        # Kiểm tra DETAIL đổi dep_status=1 cho alice nhưng vẫn 0 cho charlie
        alice.send("DETAIL\t1")
        assert alice.recv_expect("OK\tDETAIL\t1\t").split("\t")[18] == "1"
        charlie.send("DETAIL\t1")
        assert charlie.recv_expect("OK\tDETAIL\t1\t").split("\t")[18] == "0"

        for bad_can in ("CANCEL", "CANCEL\t0", "CANCEL\tx"):
            admin.send(bad_can)
            assert admin.recv_expect("ERR\tCANCEL\t400\t")
        admin.send("CANCEL\t9999")
        assert admin.recv_expect("ERR\tCANCEL\t404\t")
        admin.send("CANCEL\t1")
        assert admin.recv_expect("OK\tCANCEL\t1")
        assert alice.recv_expect("EVT\tCANCELLED\t1")
        assert alice.recv_expect("EVT\tREFUND\t1\t251")
        assert bob.recv_expect("EVT\tCANCELLED\t1")
        assert bob.recv_expect("EVT\tREFUND\t1\t251")
        # charlie không nộp cọc -> không nhận event hủy/hoàn
        assert not charlie.has_event("EVT\tCANCELLED\t1", wait_sec=0.2)
        # Hủy lại hoặc nộp cọc vào phiên đã hủy -> 409
        admin.send("CANCEL\t1")
        assert admin.recv_expect("ERR\tCANCEL\t409\t")
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("ERR\tDEPOSIT\t409\t")
        # DETAIL đổi dep_status=2 (DEP_REFUNDED)
        alice.send("DETAIL\t1")
        assert alice.recv_expect("OK\tDETAIL\t1\t").split("\t")[18] == "2"
        print("[PASS] B4. lobby DEPOSIT (400/403/404/409) & CANCEL (refund broadcast + 409 re-cancel/deposit)")

        # ---- B5: Tái đấu giá SP01 + tick_lobby() (EVT REMIND User-only + tự mở ST_ACTIVE) + can_bid ----
        open_ms = int(time.time() * 1000) + 1200
        admin.send(create_str("SP01", "Dong ho lan 2", "", "New", "JP", "", 0, open_ms, 1000000, 100000, 5000000, 20))
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t4"

        assert alice.recv_expect("EVT\tREMIND\t4\t", timeout=3.0)
        assert bob.recv_expect("EVT\tREMIND\t4\t", timeout=3.0)
        assert charlie.recv_expect("EVT\tREMIND\t4\t", timeout=3.0)
        assert not admin.has_event("EVT\tREMIND\t4\t", wait_sec=0.25), "Admin must NOT receive EVT REMIND"

        alice.send("DEPOSIT\t4")
        assert alice.recv_expect("OK\tDEPOSIT\t4\t200000")

        time.sleep(1.5)
        assert not alice.has_event("EVT\tOPENED\t4", wait_sec=0.2), "Must NOT emit EVT OPENED"
        alice.send("DETAIL\t4")
        det4 = alice.recv_expect("OK\tDETAIL\t4\t").split("\t")
        assert det4[10] == "1" and int(det4[12]) > int(det4[11]), f"Expected ST_ACTIVE and end_ms > start_ms: {det4}"
        # Không được nộp cọc hoặc hủy khi đã mở ST_ACTIVE
        bob.send("DEPOSIT\t4")
        assert bob.recv_expect("ERR\tDEPOSIT\t409\t")
        admin.send("CANCEL\t4")
        assert admin.recv_expect("ERR\tCANCEL\t409\t")

        # Kiểm tra kết quả can_bid() thông qua lệnh JOIN
        alice.send("JOIN\t4")
        assert alice.recv_expect("OK\tJOIN\t4\tBIDDER\t")
        bob.send("JOIN\t4")
        assert bob.recv_expect("OK\tJOIN\t4\tSPECTATOR\t")
        admin.send("JOIN\t4")
        assert admin.recv_expect("OK\tJOIN\t4\tSPECTATOR\t")
        print("[PASS] B5. lobby re-auction, tick_lobby() (REMIND User-only, auto-open no EVT OPENED) & can_bid()")

        # ---- B6: HISTORY (User) & LOG (Admin-only) ----
        alice.send("HISTORY\textra")
        assert alice.recv_expect("ERR\tHISTORY\t400\t")
        hist_a, ok_ha = alice.cmd_list("HISTORY", "ITEM\tHISTORY\t", "OK\tHISTORY\t")
        assert ok_ha == "OK\tHISTORY\t2" and len(hist_a) == 2
        # charlie chưa nộp cọc phiên nào -> 0 dòng
        hist_c, ok_hc = charlie.cmd_list("HISTORY", "ITEM\tHISTORY\t", "OK\tHISTORY\t")
        assert ok_hc == "OK\tHISTORY\t0" and len(hist_c) == 0

        for bad_log in ("LOG", "LOG\t0", "LOG\tabc", "LOG\t1\t2"):
            admin.send(bad_log)
            assert admin.recv_expect("ERR\tLOG\t400\t")
        admin.send("LOG\t9999")
        assert admin.recv_expect("ERR\tLOG\t404\t")

        logs1, ok_l1 = admin.cmd_list("LOG\t1", "ITEM\tLOG\t", "OK\tLOG\t")
        ev1 = {ln.split("\t")[3] for ln in logs1}
        assert ok_l1.startswith("OK\tLOG\t") and {"CREATE", "DEPOSIT", "CANCEL", "REFUND"}.issubset(ev1), ev1

        logs4, _ = admin.cmd_list("LOG\t4", "ITEM\tLOG\t", "OK\tLOG\t")
        ev4 = {ln.split("\t")[3] for ln in logs4}
        assert {"CREATE", "DEPOSIT", "OPENED"}.issubset(ev4), ev4
        print("[PASS] B6. lobby HISTORY (per-user) & Admin LOG (400/404, CREATE/DEPOSIT/CANCEL/REFUND/OPENED)")
    finally:
        for c in clients:
            try:
                c.close()
            except Exception:
                pass
        srv.terminate()
        srv.wait(timeout=5)
        cleanup_db()


def main():
    slow = "--slow" in sys.argv[1:]
    print("=== NHÓM A: TEST CLIENT (src/client/client.c) ===")
    test_client_cli_args()
    test_client_localhost_and_ipv4()
    test_client_framing_and_pong()
    test_client_clean_cr_and_password_mask()
    test_client_signals_sigint_sigterm()
    if slow:
        test_client_heartbeat_and_idle_timeout()
    else:
        print("[SKIP] A6. heartbeat/idle timeout (~42s) — pass --slow to run")

    print("\n=== NHÓM B: TEST LOBBY (src/server/lobby.c) ===")
    run_lobby_tests()

    print("\n=== ALL CLIENT & LOBBY TESTS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
