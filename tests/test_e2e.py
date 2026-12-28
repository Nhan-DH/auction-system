#!/usr/bin/env python3
"""@file test_e2e.py
@author Trịnh Đức Trung (20235854)
@brief Bộ kiểm thử tích hợp đầu-cuối (E2E) cho hệ thống đấu giá 4 bảng SQLite / 2 hạng.
@details
Kiểm tra cả độ sạch luồng `stdout` của tiến trình `auction_client` (nuốt `PONG`, mã thoát)
lẫn toàn bộ nghiệp vụ chính trên `auction_server` (đăng ký/đăng nhập/cập nhật hồ sơ/đổi mật khẩu,
tạo/hủy/hoàn cọc/tái đấu giá phiên, phân hạng VIP, nhắc lịch `ROLE_USER`, chặn rời/chuyển phòng
khi đang dẫn giá, đồng bộ `EVT\\tFEED`, mua ngay/xác nhận, 2 lần từ chối -> khóa 24h không trừ điểm,
và nhật ký kiểm toán chỉ dành cho Admin).

Yêu cầu biên dịch trước bằng `make demo` (hoặc `make asan`).
Chạy bằng lệnh: `python3 tests/test_e2e.py`.
"""

import os
import queue
import socket
import sqlite3
import subprocess
import sys
import threading
import time

## @brief Đường dẫn cơ sở dữ liệu SQLite tạm dùng riêng cho kiểm thử E2E (không ảnh hưởng DB thật).
DB_PATH = "data/e2e_test.db"


def free_port() -> int:
    """@brief Xin hệ điều hành cấp một cổng TCP loopback đang rảnh.
    @details Bind tạm một socket vào `127.0.0.1:0` để kernel tự chọn cổng trống,
    đọc số cổng qua `getsockname()[1]` rồi đóng socket ngay.
    @return Số cổng TCP khả dụng.
    """
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        # Cổng 0 để hệ điều hành tự cấp phát một cổng ephemeral chưa bị chiếm.
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class ClientProc:
    """@brief Lớp bao bọc tiến trình con `./auction_client` phục vụ giao tiếp kiểm thử qua pipe.
    @details Khởi chạy hai luồng nền daemon để đọc liên tục `stdout` (đẩy vào hàng đợi `Queue`)
    và `stderr` (lưu thành danh sách dòng để kiểm tra log/che mật khẩu), giúp các assertion chờ
    sự kiện có timeout mà không bị deadlock pipe.
    """

    def __init__(self, host: str, port: int, verbose: bool = True):
        """@brief Khởi động tiến trình `./auction_client` và mở các luồng đọc nền.
        @param host Địa chỉ IP hoặc hostname của server.
        @param port Cổng TCP của server.
        @param verbose Bật cờ `-v` để ghi chi tiết log ra `stderr`.
        """
        # Lắp ghép lệnh chạy client và bật cờ -v khi cần thu log debug từ stderr.
        cmd = ["./auction_client", host, str(port)]
        if verbose:
            cmd.append("-v")
        # Mở tiến trình con ở chế độ line-buffered (bufsize=1) qua pipe văn bản.
        self.proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
        )
        # Hàng đợi chứa các dòng stdout, bộ đệm giữ tạm sự kiện EVT\t đến sớm và danh sách log stderr.
        self.q: "queue.Queue[str]" = queue.Queue()
        self.pending_events = []
        self.stderr_lines = []
        # Chạy 2 luồng daemon để hút liên tục stdout/stderr, tránh đầy bộ đệm pipe gây deadlock.
        threading.Thread(target=self._read_out, daemon=True).start()
        threading.Thread(target=self._read_err, daemon=True).start()

    def _read_out(self):
        """@brief Luồng nền đọc từng dòng `stdout` từ `auction_client` và đưa vào hàng đợi `self.q`."""
        assert self.proc.stdout is not None
        for line in self.proc.stdout:
            self.q.put(line.rstrip("\r\n"))

    def _read_err(self):
        """@brief Luồng nền thu thập các dòng log `stderr` từ `auction_client` vào `self.stderr_lines`."""
        assert self.proc.stderr is not None
        for line in self.proc.stderr:
            self.stderr_lines.append(line.rstrip("\r\n"))

    def send(self, line: str):
        """@brief Gửi một dòng lệnh giao thức (tự nối `\\n` và flush) tới `stdin` của client.
        @param line Nội dung lệnh giao thức chưa có ký tự xuống dòng.
        """
        assert self.proc.stdin is not None
        self.proc.stdin.write(line + "\n")
        self.proc.stdin.flush()

    def recv(self, timeout: float = 5.0) -> str:
        """@brief Lấy một dòng giao thức tiếp theo từ hàng đợi `stdout` có giới hạn timeout.
        @param timeout Thời gian chờ tối đa tính bằng giây.
        @return Dòng văn bản đã cắt bỏ `\\r\\n`.
        """
        return self.q.get(timeout=timeout)

    def recv_expect(self, prefix: str, timeout: float = 5.0) -> str:
        """@brief Chờ và trả về dòng phản hồi/sự kiện đầu tiên bắt đầu bằng `prefix`.
        @details
        Trước tiên kiểm tra bộ đệm `self.pending_events` (chứa các `EVT\\t` đến sớm trong lệnh khác).
        Nếu chưa có thì tiếp tục đọc từ hàng đợi cho tới khi khớp `prefix` hoặc hết hạn `timeout`;
        đồng thời assert `PONG` tuyệt đối không được rò rỉ ra `stdout`.
        @param prefix Tiền tố dòng mong đợi (ví dụ `OK\\tLOGIN\\t`, `EVT\\tREMIND\\t`).
        @param timeout Thời gian chờ tối đa (giây).
        @return Dòng giao thức khớp `prefix`.
        """
        # Ưu tiên lấy sự kiện đã đến sớm và được giữ tạm trong pending_events.
        for i, ev in enumerate(self.pending_events):
            if ev.startswith(prefix):
                return self.pending_events.pop(i)
        # Đặt hạn chót đơn điệu (monotonic) để tránh sai lệch khi đồng hồ hệ thống thay đổi.
        deadline = time.monotonic() + timeout
        other = []
        while True:
            rem = max(0.05, deadline - time.monotonic())
            line = self.recv(timeout=rem)
            # Đảm bảo client luôn nuốt heartbeat PONG nội bộ, không rò rỉ ra stdout.
            assert line != "PONG", "auction_client leaked PONG to stdout!"
            if line.startswith(prefix):
                return line
            # Nếu gặp sự kiện khác đến trước thì giữ lại thay vì vứt bỏ; dòng khác ghi vào other để debug.
            if line.startswith("EVT\t"):
                self.pending_events.append(line)
            else:
                other.append(line)
            if time.monotonic() >= deadline:
                raise AssertionError(f"Timed out waiting for {prefix!r}; got {other} pending={self.pending_events}")

    def cmd_list(self, cmd: str, item_prefix: str, ok_prefix: str, timeout: float = 5.0):
        """@brief Gửi lệnh trả về nhiều dòng danh sách và gom kết quả cho tới dòng kết thúc `OK`.
        @details Các sự kiện `EVT\\t` xen giữa được đẩy vào `self.pending_events` để không bị mất.
        Kiểm tra không có dòng `PONG` rò rỉ và fail ngay nếu gặp dòng bất thường.
        @param cmd Dòng lệnh gửi đi (`LIST`, `HISTORY`, `LOG\\t<sid>`...).
        @param item_prefix Tiền tố của từng dòng phần tử (`ITEM\\t...`).
        @param ok_prefix Tiền tố của dòng tổng kết (`OK\\t...`).
        @param timeout Thời gian chờ tối đa (giây).
        @return Bộ `(items, ok_line)` gồm danh sách các dòng phần tử và dòng `OK`.
        """
        # Gửi lệnh yêu cầu danh sách và đọc liên tiếp cho tới khi gặp dòng kết thúc OK.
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
                # Đẩy các sự kiện đẩy bất đồng bộ xen giữa sang pending_events để assertion sau kiểm tra.
                self.pending_events.append(line)
            else:
                raise AssertionError(f"Unexpected line for {cmd!r}: {line!r}")

    def has_event(self, prefix: str, wait_sec: float = 0.4) -> bool:
        """@brief Kiểm tra có nhận được sự kiện bắt đầu bằng `prefix` trong khoảng `wait_sec` hay không.
        @details Kiểm tra cả `self.pending_events` lẫn dữ liệu mới đến từ hàng đợi (vẫn giữ lại mọi
        dòng `EVT\\t` đọc được để các assertion phía sau không bị bỏ lỡ).
        @param prefix Tiền tố sự kiện cần dò.
        @param wait_sec Khoảng thời gian chờ tối đa (giây).
        @return `True` nếu tìm thấy sự kiện khớp, `False` nếu hết thời gian mà không thấy.
        """
        # Kiểm tra trước xem sự kiện cần tìm đã nằm sẵn trong hàng đợi pending_events chưa.
        if any(ev.startswith(prefix) for ev in self.pending_events):
            return True
        # Tiếp tục lắng nghe thêm trong khoảng wait_sec; mọi EVT\t đọc được đều được lưu lại.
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
        """@brief Đóng `stdin` của client và chờ tiến trình con kết thúc sạch sẽ.
        @return Mã thoát (exit code) của tiến trình `auction_client`.
        """
        # Đóng stdin gửi tín hiệu EOF để auction_client tự thoát an toàn với mã 0.
        if self.proc.stdin and not self.proc.stdin.closed:
            self.proc.stdin.close()
        return self.proc.wait(timeout=5)


def cleanup_db():
    """@brief Xóa tệp SQLite kiểm thử tạm `DB_PATH` cùng các tệp phụ `-wal`, `-shm`, `-journal`."""
    # Dọn cả tệp chính và các tệp nhật ký WAL/SHM/journal còn sót sau khi tắt server.
    for suffix in ("", "-wal", "-shm", "-journal"):
        p = DB_PATH + suffix
        if os.path.exists(p):
            os.remove(p)


def test_client_stdout_purity():
    """@brief Kiểm thử độ sạch `stdout`, cơ chế nuốt `PONG` và mã thoát (0, 2) của `auction_client`.
    @details Dựng socket TCP giả lập để gửi ghép `PONG\\nOK\\tHELLO\\t1\\n`, xác nhận client chỉ
    xuất `OK\\tHELLO\\t1` ra `stdout`, có ghi log `[CLIENT]` ra `stderr`, thoát mã `0` khi đóng
    `stdin` và thoát mã `2` khi server chủ động đóng kết nối.
    """
    # Dựng server TCP loopback giả lập để chủ động kiểm soát byte gửi về client.
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    port = srv.getsockname()[1]
    srv.listen(1)

    # Kịch bản 1: gửi ghép PONG + OK -> stdout chỉ được nhận dòng OK, log có "[CLIENT]", đóng stdin trả mã 0.
    cli = ClientProc("127.0.0.1", port, verbose=True)
    conn, _ = srv.accept()
    conn.sendall(b"PONG\nOK\tHELLO\t1\n")
    assert cli.recv(timeout=3.0) == "OK\tHELLO\t1"
    assert cli.close() == 0
    assert any("[CLIENT]" in ln for ln in cli.stderr_lines)
    conn.close()

    # Kịch bản 2: server đóng kết nối đột ngột -> client phải thoát với mã lỗi 2.
    cli2 = ClientProc("127.0.0.1", port, verbose=False)
    conn2, _ = srv.accept()
    conn2.close()
    assert cli2.proc.wait(timeout=5) == 2
    srv.close()
    print("[PASS] auction_client stdout purity + PONG swallow + exit codes (0, 2)")


def test_full_flow():
    """@brief Chạy kịch bản kiểm thử tích hợp đầy đủ từ đăng ký tới đối soát SQLite và khóa 24h.
    @details
    Khởi động `./auction_server` trên cổng ngẫu nhiên với DB tạm `DB_PATH`, kết nối 3 client
    (`admin`, `alice`, `bob`) để xác minh:
    - Auth, `PROFILE`, `UPDATE`, `PASSWD`, kiểm tra tham số thừa (`400`).
    - Kiểm tra ràng buộc `CREATE`, làm tròn tiền cọc, hủy phiên hoàn cọc, tái đấu giá mã sản phẩm.
    - Phân quyền hạng VIP, nhắc lịch `EVT\\tREMIND` chỉ gửi tới `ROLE_USER`.
    - `JOIN` idempotent, Admin tự chuyển phòng, Bidder bị chặn chuyển/rời phòng khi đang dẫn giá (`409`).
    - `BID`, báo bước giá tối thiểu (`422`), `OUTBID`, đồng bộ `EVT\\tFEED` khi rời rồi vào lại phòng.
    - `BUYNOW` + `CONFIRM` nâng hạng VIP, `LOG` chỉ Admin, `HISTORY` cho User.
    - 2 lần `REJECT` kích hoạt khóa đấu giá nhưng không trừ điểm tích lũy.
    - Kiểm tra lược đồ SQLite đúng 4 bảng và log `stderr` không làm lộ mật khẩu.
    """
    # Khởi tạo DB sạch và bật tiến trình server trên cổng loopback rảnh.
    cleanup_db()
    port = free_port()
    srv = subprocess.Popen(
        ["./auction_server", str(port), DB_PATH, "-v"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    time.sleep(0.4)
    clients = []
    try:
        # Kết nối đồng thời 3 tiến trình client đại diện cho admin, alice và bob.
        admin = ClientProc("127.0.0.1", port)
        alice = ClientProc("127.0.0.1", port)
        bob = ClientProc("127.0.0.1", port)
        clients.extend([admin, alice, bob])

        # Kiểm tra xác thực, chặn tham số thừa (400), và luồng PROFILE / UPDATE / PASSWD / LOGOUT.
        admin.send("LOGIN\tadmin\tadmin123")
        assert admin.recv_expect("OK\tLOGIN\t").startswith("OK\tLOGIN\t1\t1\t")
        admin.send("USERS\textra")
        assert admin.recv_expect("ERR\tUSERS\t400\t")

        alice.send("REGISTER\talice\tsecret123\t0911111111\talice@test.com")
        assert alice.recv_expect("OK\tREGISTER\t") == "OK\tREGISTER\t2"
        alice.send("LOGIN\talice\tsecret123")
        assert alice.recv_expect("OK\tLOGIN\t").startswith("OK\tLOGIN\t2\t0\t")
        alice.send("PROFILE")
        assert alice.recv_expect("OK\tPROFILE\t2\talice\t0911111111\talice@test.com\t")
        alice.send("UPDATE\t0911111199\talice2@test.com")
        assert alice.recv_expect("OK\tUPDATE") == "OK\tUPDATE"
        alice.send("PASSWD\tsecret123\tnewpass123")
        assert alice.recv_expect("OK\tPASSWD") == "OK\tPASSWD"
        alice.send("LOGOUT\textra")
        assert alice.recv_expect("ERR\tLOGOUT\t400\t")
        alice.send("LOGOUT")
        assert alice.recv_expect("OK\tLOGOUT") == "OK\tLOGOUT"
        alice.send("LOGIN\talice\tnewpass123")
        assert alice.recv_expect("OK\tLOGIN\t2\t0\t")

        bob.send("REGISTER\tbob\tsecret123\t0922222222\tbob@test.com")
        assert bob.recv_expect("OK\tREGISTER\t") == "OK\tREGISTER\t3"
        bob.send("LOGIN\tbob\tsecret123")
        assert bob.recv_expect("OK\tLOGIN\t3\t0\t")

        # Kiểm tra ràng buộc CREATE (hạng phòng chỉ 0..1, giờ mở phải ở tương lai, bước giá >= 1/10).
        now_ms = int(time.time() * 1000)
        admin.send(f"CREATE\tBADT\tItem\t\tTot\tVN\t\t2\t{now_ms + 60000}\t1000000\t100000\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")
        admin.send(f"CREATE\tBADP\tItem\t\tTot\tVN\t\t0\t{now_ms - 1000}\t1000000\t100000\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")
        admin.send(f"CREATE\tBADS\tItem\t\tTot\tVN\t\t0\t{now_ms + 60000}\t1000000\t99999\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")

        # Tạo phiên sid=1: kiểm tra làm tròn cọc half-up (1002*25/100=250.5 -> 251) và end_ms=0 khi ST_UPCOMING.
        admin.send(f"CREATE\tSP01\tWatch\tassets/w.jpg\tNew\tJP\tNo\t0\t{now_ms + 60000}\t1002\t200\t6000\t25")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t1"
        items, ok_list = admin.cmd_list("LIST", "ITEM\tLIST\t", "OK\tLIST\t")
        assert len(items) == 1 and ok_list == "OK\tLIST\t1"
        assert "\t0\t1002\t0\t251\t" in items[0], f"Expected end_ms=0 and dep=251 in {items[0]}"

        # Nộp cọc, chặn nộp trùng (409), hủy phiên hoàn cọc và phát đúng EVT\tCANCELLED + EVT\tREFUND.
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("OK\tDEPOSIT\t1\t251")
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("ERR\tDEPOSIT\t409\t")
        admin.send("CANCEL\t1")
        assert admin.recv_expect("OK\tCANCEL\t1")
        assert alice.recv_expect("EVT\tCANCELLED\t1")
        assert alice.recv_expect("EVT\tREFUND\t1\t251")

        # Kiểm tra phân quyền hạng phòng VIP (min_tier=1 -> tài khoản Thường bị từ chối 403 khi nộp cọc).
        admin.send(f"CREATE\tVIP1\tRing\t\tNew\tFR\t\t1\t{now_ms + 60000}\t10000000\t1000000\t0\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t2"
        alice.send("DEPOSIT\t2")
        assert alice.recv_expect("ERR\tDEPOSIT\t403\t")

        # Tái đấu giá mã SP01 thành sid=3 (giá mua ngay 50 triệu để test lên hạng VIP) và xác minh nhắc lịch.
        open_ms = int(time.time() * 1000) + 1200
        admin.send(f"CREATE\tSP01\tWatch VIP\t\tNew\tJP\t\t0\t{open_ms}\t10000000\t1000000\t50000000\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t3"
        # EVT\tREMIND chỉ gửi cho tài khoản ROLE_USER đang online (alice, bob), tuyệt đối không gửi Admin.
        assert alice.recv_expect("EVT\tREMIND\t3\t", timeout=3.0)
        assert bob.recv_expect("EVT\tREMIND\t3\t", timeout=3.0)
        assert not admin.has_event("EVT\tREMIND\t3\t", wait_sec=0.3), "Admin must NOT receive EVT REMIND!"

        alice.send("DEPOSIT\t3")
        assert alice.recv_expect("OK\tDEPOSIT\t3\t2000000")
        bob.send("DEPOSIT\t3")
        assert bob.recv_expect("OK\tDEPOSIT\t3\t2000000")

        # Tạo phiên sid=4 cùng giờ mở để kiểm tra tự chuyển phòng của Admin và chặn chuyển phòng của Bidder (409).
        admin.send(f"CREATE\tSP04\tCamera\t\tGood\tDE\t\t0\t{open_ms}\t1000000\t100000\t5000000\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t4"

        # Chờ phiên sid=3 và sid=4 tự động mở sang ST_ACTIVE (hệ thống không phát EVT\tOPENED).
        time.sleep(1.5)
        assert not alice.has_event("EVT\tOPENED\t", wait_sec=0.2)
        alice.send("DETAIL\t3")
        det3 = alice.recv_expect("OK\tDETAIL\t3\t")
        assert "\t1\t" in det3  # Xác nhận cột trạng thái là ST_ACTIVE (1).

        # Kiểm tra JOIN idempotent, Admin tự động chuyển phòng, Bidder bị chặn chuyển khi chưa LEAVE.
        admin.send("JOIN\t3")
        assert admin.recv_expect("OK\tJOIN\t3\tSPECTATOR\t")
        admin.send("JOIN\t4")
        assert admin.recv_expect("OK\tJOIN\t4\tSPECTATOR\t")  # Admin được phép chuyển phòng trực tiếp.
        admin.send("LEAVE\textra")
        assert admin.recv_expect("ERR\tLEAVE\t400\t")
        admin.send("LEAVE")
        assert admin.recv_expect("OK\tLEAVE\t4")

        alice.send("JOIN\t3")
        assert alice.recv_expect("OK\tJOIN\t3\tBIDDER\t10000000\t1000000\t50000000")
        assert alice.recv_expect("EVT\tROOM\t3\t0\t-\t")
        alice.send("JOIN\t3")
        assert alice.recv_expect("OK\tJOIN\t3\tBIDDER\t")  # JOIN lại cùng phòng có tính idempotent.
        alice.send("JOIN\t4")
        assert alice.recv_expect("ERR\tJOIN\t409\t")  # Bidder đang trong phòng phải LEAVE trước khi đổi.

        bob.send("JOIN\t3")
        assert bob.recv_expect("OK\tJOIN\t3\tBIDDER\t")

        # Kiểm tra BID, chặn rời/chuyển phòng khi đang dẫn giá (409), báo giá tối thiểu (422), OUTBID và đồng bộ FEED.
        alice.send("BID\t3\t10000000")
        assert alice.recv_expect("OK\tBID\t3\t10000000")
        alice.send("LEAVE")
        assert alice.recv_expect("ERR\tLEAVE\t409\t")
        alice.send("JOIN\t4")
        assert alice.recv_expect("ERR\tJOIN\t409\t")

        bob.send("BID\t3\t10000000")
        err422 = bob.recv_expect("ERR\tBID\t422\t")
        assert "11000000" in err422
        bob.send("BID\t3\t12000000")
        assert bob.recv_expect("OK\tBID\t3\t12000000")
        assert alice.recv_expect("EVT\tOUTBID\t3\t12000000\tbob")

        # Sau khi bị vượt giá, alice có thể rời phòng rồi vào lại và nhận đầy đủ lịch sử EVT\tFEED đồng bộ.
        alice.send("LEAVE")
        assert alice.recv_expect("OK\tLEAVE\t3")
        alice.pending_events = [e for e in alice.pending_events if not e.startswith("EVT\tFEED\t3\t")]
        alice.send("JOIN\t3")
        assert alice.recv_expect("OK\tJOIN\t3\tBIDDER\t")
        f1 = alice.recv_expect("EVT\tFEED\t3\t")
        f2 = alice.recv_expect("EVT\tFEED\t3\t")
        f3 = alice.recv_expect("EVT\tFEED\t3\t")
        assert "\tOPENED\t-\t" in f1, f1
        assert "\tBID\talice\t10000000" in f2, f2
        assert "\tBID\tbob\t12000000" in f3, f3
        bob.send("UNDO\t3")
        assert bob.recv_expect("ERR\tUNDO\t400\t")

        # Kiểm tra luồng mua ngay (BUYNOW) -> xác nhận (CONFIRM) cộng đủ 50 triệu điểm nâng hạng VIP.
        alice.send("BUYNOW\t3")
        assert alice.recv_expect("OK\tBUYNOW\t3\t50000000")
        assert alice.recv_expect("EVT\tENDED\t3\t1\talice\t50000000")
        assert alice.recv_expect("EVT\tWIN\t3\t50000000\t2000000\t48000000\t")
        assert bob.recv_expect("EVT\tREFUND\t3\t2000000")

        alice.send("CONFIRM\t3")
        assert alice.recv_expect("OK\tCONFIRM\t3\t48000000\t50000000\t1")
        assert alice.recv_expect("EVT\tTIER\t1\t50000000")

        # Kiểm tra LOG chỉ dành cho Admin (User nhận 403) và HISTORY chỉ tổng hợp các phiên User đã nộp cọc.
        alice.send("LOG\t3")
        assert alice.recv_expect("ERR\tLOG\t403\t")
        admin_logs, _ = admin.cmd_list("LOG\t3", "ITEM\tLOG\t", "OK\tLOG\t")
        assert any("\tTIER\t" in ln for ln in admin_logs)
        hist, ok_hist = alice.cmd_list("HISTORY", "ITEM\tHISTORY\t", "OK\tHISTORY\t")
        assert len(hist) == 2 and ok_hist == "OK\tHISTORY\t2"

        # Kiểm tra 2 lần từ chối giải (REJECT) -> khóa đấu giá 24h (60s ở DEMO_MODE), không trừ điểm tích lũy.
        for idx, code in enumerate(("REJ1", "REJ2"), start=5):
            st_ms = int(time.time() * 1000) + 600
            admin.send(f"CREATE\t{code}\tItem{idx}\t\tNew\tVN\t\t0\t{st_ms}\t1000000\t100000\t5000000\t20")
            assert admin.recv_expect("OK\tCREATE\t") == f"OK\tCREATE\t{idx}"
            alice.send(f"DEPOSIT\t{idx}")
            assert alice.recv_expect(f"OK\tDEPOSIT\t{idx}\t200000")
            time.sleep(0.8)
            alice.send(f"JOIN\t{idx}")
            assert alice.recv_expect(f"OK\tJOIN\t{idx}\tBIDDER\t")
            alice.send(f"BUYNOW\t{idx}")
            assert alice.recv_expect(f"OK\tBUYNOW\t{idx}\t5000000")
            alice.send(f"REJECT\t{idx}")
            ok_rej = alice.recv_expect(f"OK\tREJECT\t{idx}\t")
            assert alice.recv_expect(f"EVT\tFORFEIT\t{idx}\t200000")
            if idx == 5:
                assert ok_rej == f"OK\tREJECT\t{idx}\t1\t0"
            else:
                assert ok_rej.startswith(f"OK\tREJECT\t{idx}\t0\t")
                assert alice.recv_expect("EVT\tPENALTY\t")

        # Xác nhận alice vẫn giữ nguyên 50 triệu điểm, vi phạm reset về 0 và đang bị chặn nộp cọc do khóa.
        alice.send("PROFILE")
        prof = alice.recv_expect("OK\tPROFILE\t2\t")
        assert "\t50000000\t0\t" in prof, f"Expected unchanged 50M points and viol=0 in {prof}"
        admin.send(f"CREATE\tLOCK1\tLocked\t\tNew\tVN\t\t0\t{int(time.time() * 1000) + 60000}\t1000000\t100000\t0\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t7"
        alice.send("DEPOSIT\t7")
        assert alice.recv_expect("ERR\tDEPOSIT\t403\t")

        # Đối soát lược đồ SQLite: đúng 4 bảng (không còn bảng items) và có đủ log REJECT/FORFEIT/LOCK.
        con = sqlite3.connect(DB_PATH)
        tables = {r[0] for r in con.execute("SELECT name FROM sqlite_master WHERE type='table'")}
        assert {"users", "sessions", "participants", "auction_logs"}.issubset(tables)
        assert "items" not in tables
        ev6 = {r[0] for r in con.execute("SELECT event_type FROM auction_logs WHERE session_id=6")}
        assert {"REJECT", "FORFEIT", "LOCK"}.issubset(ev6), ev6
        con.close()

        # Xác nhận log stderr của client không làm lộ mật khẩu rõ cũ lẫn mới.
        assert not any("newpass123" in ln or "secret123" in ln for ln in alice.stderr_lines)
        print("[PASS] full E2E flow (4 tables, 2 tiers, REMIND User-only, PROFILE/UPDATE/PASSWD, JOIN auto-switch, BUYNOW/VIP, 2x REJECT->LOCK no point deduct, Admin-only LOG)")
    finally:
        # Đóng toàn bộ tiến trình client, tắt server và xóa DB tạm bất kể test pass hay fail.
        for c in clients:
            try:
                c.close()
            except Exception:
                pass
        srv.terminate()
        srv.wait(timeout=5)
        cleanup_db()


def main():
    """@brief Điểm vào chính chạy lần lượt các hàm kiểm thử E2E.
    @return Mã thoát `0` khi mọi kiểm tra đều vượt qua.
    """
    test_client_stdout_purity()
    test_full_flow()
    print("=== ALL E2E CHECKS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
