#!/usr/bin/env python3
"""@file test_load_bots.py
@author Trịnh Đức Trung (20235854)
@brief Bộ bot kiểm thử độ tải đa kịch bản (thuần Python asyncio, không cần GUI) cho hệ thống đấu giá.
@details
Kiểm tra toàn diện 4 chiều tải của server mà không ảnh hưởng `data/auction.db`:
1. `conn`   — Độ tải số kết nối TCP đồng thời (`MAX_CLIENTS=1000`, `FD_SETSIZE=1024`), heartbeat `PING`/`PONG`.
2. `room`   — Độ tải trong cùng 1 phòng đấu giá (nhiều `BIDDER` + `SPECTATOR`, cạnh tranh `BID`, tốc độ broadcast `EVT\\tROOM`/`EVT\\tFEED`/`EVT\\tOUTBID`, kiểm tra đồng bộ giá cuối & leader).
3. `multi`  — Độ tải nhiều phòng đấu giá mở song song (`rooms x bots_per_room`, đo `CREATE`/`LIST`/`DEPOSIT`/`JOIN`/`BID`, kiểm tra cách ly phòng).
4. `limits` — Đo trần số phòng mở đồng thời (`MAX_SESSIONS=512`) và độ trễ `LIST` khi đầy phiên.

Ví dụ chạy nhanh (tự khởi chạy `./auction_server` trên DB tạm):
    make demo && python3 tests/test_load_bots.py --profile quick
    python3 tests/test_load_bots.py --profile standard
    python3 tests/test_load_bots.py --profile heavy
    python3 tests/test_load_bots.py --scenario conn --conn-clients 1020 --hold-sec 3
Bắn tải vào server đang chạy sẵn qua LAN (CHỈ dùng với server được phép test):
    python3 tests/test_load_bots.py --host 192.168.0.106 --port 5500 --scenario room --room-bots 40 --room-bids 100
"""

import argparse
import asyncio
from collections import deque
from contextlib import contextmanager
import os
import socket
import subprocess
import sys
import time
from typing import Optional

SERVER_BIN = "./auction_server"
DEFAULT_DB = "data/load_bot_test.db"

PROFILES = {
    "quick": dict(conn_clients=200, hold_sec=3.0, room_bots=40, room_bids=120, rooms=20, bots_per_room=4, bids_per_room=6),
    "standard": dict(conn_clients=500, hold_sec=5.0, room_bots=80, room_bids=250, rooms=40, bots_per_room=5, bids_per_room=8),
    "heavy": dict(conn_clients=1020, hold_sec=6.0, room_bots=120, room_bids=400, rooms=80, bots_per_room=5, bids_per_room=10),
}


def free_port() -> int:
    """@brief Xin hệ điều hành cấp một cổng TCP loopback đang rảnh."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def cleanup_db(db_path: str):
    """@brief Xóa tệp SQLite tạm cùng các tệp `-wal`, `-shm`, `-journal`."""
    for suffix in ("", "-wal", "-shm", "-journal"):
        p = db_path + suffix
        if os.path.exists(p):
            os.remove(p)


def percentile(samples: list[float], pct: float) -> float:
    """@brief Tính phân vị (p50/p95/p99) cho danh sách độ trễ ms."""
    if not samples:
        return 0.0
    s = sorted(samples)
    idx = min(len(s) - 1, max(0, int(round((pct / 100.0) * (len(s) - 1)))))
    return s[idx]


def fmt_lat(samples: list[float]) -> str:
    if not samples:
        return "n/a"
    return (
        f"p50={percentile(samples, 50):.1f}ms "
        f"p95={percentile(samples, 95):.1f}ms "
        f"p99={percentile(samples, 99):.1f}ms "
        f"max={max(samples):.1f}ms"
    )


@contextmanager
def managed_server(db_path: str):
    """@brief Khởi chạy `./auction_server` cô lập cho mỗi kịch bản và dọn sạch khi kết thúc."""
    if not (os.path.isfile(SERVER_BIN) and os.access(SERVER_BIN, os.X_OK)):
        raise SystemExit("Chưa có ./auction_server! Hãy chạy `make demo` trước.")
    cleanup_db(db_path)
    port = free_port()
    proc = subprocess.Popen(
        [SERVER_BIN, str(port), db_path],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                break
        except OSError:
            time.sleep(0.05)
    else:
        proc.terminate()
        raise RuntimeError(f"Server không mở được cổng {port}")
    try:
        yield "127.0.0.1", port
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=3)
        cleanup_db(db_path)


class AsyncBot:
    """@brief Một bot TCP async hỗ trợ đầy đủ giao thức, tách sự kiện đẩy và đo độ trễ lệnh."""

    def __init__(self, host: str, port: int, name: str, ping_interval: float = 10.0, timeout: float = 15.0):
        self.host = host
        self.port = port
        self.name = name
        self.ping_interval = ping_interval
        self.timeout = timeout

        self.reader: Optional[asyncio.StreamReader] = None
        self.writer: Optional[asyncio.StreamWriter] = None
        self._reader_task: Optional[asyncio.Task] = None
        self._ping_task: Optional[asyncio.Task] = None
        self._lock = asyncio.Lock()

        # Hàng đợi phản hồi cho lệnh đang chờ (tương thích FIFO của giao thức)
        self._pending: deque[tuple[str, list[str], asyncio.Future]] = deque()
        self._pong_waiter: Optional[asyncio.Future] = None

        self.closed = False
        self.error: Optional[str] = None
        self.uid: Optional[int] = None
        self.username: str = ""
        self.joined_sid: Optional[int] = None

        # Thống kê sự kiện đẩy thời gian thực
        self.evt_room = 0
        self.evt_feed = 0
        self.evt_outbid = 0
        self.evt_remind = 0
        self.evt_other = 0
        self.wrong_room_events = 0
        self.latest_price: int = 0
        self.latest_leader: str = "-"
        self.room_start_price: int = 0
        self.room_step: int = 0

    async def connect(self) -> float:
        t0 = time.monotonic()
        self.reader, self.writer = await asyncio.wait_for(
            asyncio.open_connection(self.host, self.port), self.timeout
        )
        self._reader_task = asyncio.create_task(self._reader_loop())
        self._ping_task = asyncio.create_task(self._ping_loop())
        return (time.monotonic() - t0) * 1000.0

    async def _reader_loop(self):
        assert self.reader is not None
        try:
            while True:
                raw = await self.reader.readline()
                if not raw:
                    raise ConnectionError("server closed connection")
                line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
                if not line:
                    continue
                if line == "PONG":
                    if self._pong_waiter and not self._pong_waiter.done():
                        self._pong_waiter.set_result(True)
                    continue
                if line.startswith("EVT\t"):
                    self._handle_event(line)
                    continue
                if not self._pending:
                    continue
                cmd, items, fut = self._pending[0]
                if line.startswith(f"ITEM\t{cmd}\t"):
                    items.append(line)
                elif line.startswith(f"OK\t{cmd}") or line.startswith(f"ERR\t{cmd}\t"):
                    self._pending.popleft()
                    if not fut.done():
                        fut.set_result((line, items))
                else:
                    # Dự phòng dòng phản hồi lệch lệnh
                    self._pending.popleft()
                    if not fut.done():
                        fut.set_result((line, items))
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            self.error = str(exc) or type(exc).__name__
            while self._pending:
                _, _, fut = self._pending.popleft()
                if not fut.done():
                    fut.set_exception(ConnectionError(self.error))
            if self._pong_waiter and not self._pong_waiter.done():
                self._pong_waiter.set_exception(ConnectionError(self.error))

    def _handle_event(self, line: str):
        parts = line.split("\t")
        ev = parts[1] if len(parts) > 1 else ""
        if ev == "ROOM":
            self.evt_room += 1
            if len(parts) >= 5:
                sid = int(parts[2])
                if self.joined_sid is not None and sid != self.joined_sid:
                    self.wrong_room_events += 1
                self.latest_price = int(parts[3])
                self.latest_leader = parts[4]
        elif ev == "FEED":
            self.evt_feed += 1
            if len(parts) >= 3 and self.joined_sid is not None and int(parts[2]) != self.joined_sid:
                self.wrong_room_events += 1
        elif ev == "OUTBID":
            self.evt_outbid += 1
            if len(parts) >= 3 and self.joined_sid is not None and int(parts[2]) != self.joined_sid:
                self.wrong_room_events += 1
        elif ev == "REMIND":
            self.evt_remind += 1
        else:
            self.evt_other += 1

    async def _ping_loop(self):
        try:
            while not self.closed:
                await asyncio.sleep(self.ping_interval)
                await self.ping()
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            self.error = str(exc) or type(exc).__name__

    async def ping(self) -> float:
        assert self.writer is not None
        loop = asyncio.get_running_loop()
        t0 = time.monotonic()
        self._pong_waiter = loop.create_future()
        self.writer.write(b"PING\n")
        await asyncio.wait_for(self.writer.drain(), self.timeout)
        await asyncio.wait_for(self._pong_waiter, self.timeout)
        return (time.monotonic() - t0) * 1000.0

    async def cmd(self, line: str) -> tuple[str, list[str], float]:
        assert self.writer is not None
        cmd_name = line.split("\t", 1)[0]
        async with self._lock:
            loop = asyncio.get_running_loop()
            fut = loop.create_future()
            self._pending.append((cmd_name, [], fut))
            t0 = time.monotonic()
            self.writer.write((line + "\n").encode("utf-8"))
            await asyncio.wait_for(self.writer.drain(), self.timeout)
            resp, items = await asyncio.wait_for(fut, self.timeout)
            return resp, items, (time.monotonic() - t0) * 1000.0

    async def register_and_login(self, username: str, phone: str, email: str, password: str = "bot123") -> float:
        self.username = username
        r_reg, _, _ = await self.cmd(f"REGISTER\t{username}\t{password}\t{phone}\t{email}")
        if not r_reg.startswith("OK\tREGISTER\t") and "\t409\t" not in r_reg:
            raise RuntimeError(f"REGISTER failed for {username}: {r_reg}")
        r_log, _, lat = await self.cmd(f"LOGIN\t{username}\t{password}")
        if not r_log.startswith("OK\tLOGIN\t"):
            raise RuntimeError(f"LOGIN failed for {username}: {r_log}")
        self.uid = int(r_log.split("\t")[2])
        return lat

    async def close(self):
        if self.closed:
            return
        self.closed = True
        for t in (self._ping_task, self._reader_task):
            if t:
                t.cancel()
        if self.writer:
            self.writer.close()
            try:
                await self.writer.wait_closed()
            except Exception:
                pass
        for t in (self._ping_task, self._reader_task):
            if t:
                try:
                    await t
                except (asyncio.CancelledError, Exception):
                    pass

    @property
    def total_events(self) -> int:
        return self.evt_room + self.evt_feed + self.evt_outbid + self.evt_remind + self.evt_other


async def close_all(bots: list[AsyncBot]):
    await asyncio.gather(*(b.close() for b in bots), return_exceptions=True)


def make_create_cmd(code: str, start_ms: int, start_price: int = 10000, step: int = 1000) -> str:
    return "\t".join([
        "CREATE", code, f"Item {code}", "", "New", "VN", "",
        "0", str(start_ms), str(start_price), str(step), "0", "20",
    ])


# ==============================================================================
# KỊCH BẢN 1 — ĐỘ TẢI KẾT NỐI CLIENT ĐỒNG THỜI
# ==============================================================================

async def scenario_conn(host: str, port: int, max_clients: int, hold_sec: float, ramp_delay: float = 0.004):
    print(f"\n[1/4] KỊCH BẢN CONN — Mở tối đa {max_clients} kết nối TCP & giữ {hold_sec:.1f}s")
    bots: list[AsyncBot] = []
    conn_lats: list[float] = []
    ping_lats: list[float] = []
    first_failed: Optional[int] = None
    fail_reason = ""
    t_start = time.monotonic()

    try:
        for i in range(1, max_clients + 1):
            bot = AsyncBot(host, port, f"conn_{i}", ping_interval=10.0, timeout=5.0)
            try:
                clat = await bot.connect()
                plat = await bot.ping()
                conn_lats.append(clat)
                ping_lats.append(plat)
                bots.append(bot)
            except Exception as exc:
                await bot.close()
                first_failed = i
                fail_reason = str(exc) or type(exc).__name__
                break
            if ramp_delay > 0:
                await asyncio.sleep(ramp_delay)

        peak = len(bots)
        await asyncio.sleep(hold_sec)
        # Kiểm tra toàn bộ bot còn sống sau thời gian giữ tải
        lost = sum(1 for b in bots if b.error is not None)
        elapsed = time.monotonic() - t_start

        print(f"  - Kết nối sống đỉnh: {peak}/{max_clients}")
        if first_failed is not None:
            print(f"  - Kết nối bị từ chối đầu tiên: #{first_failed} ({fail_reason})")
        else:
            print("  - Không có kết nối bị từ chối (server chịu được ít nhất mức này)")
        print(f"  - Rớt kết nối khi giữ tải: {lost}")
        print(f"  - Độ trễ connect: {fmt_lat(conn_lats)}")
        print(f"  - Độ trễ PING/PONG: {fmt_lat(ping_lats)}")
        print(f"  - Thời gian chạy: {elapsed:.2f}s")
        return dict(
            scenario="conn", peak=peak, max_clients=max_clients,
            first_failed=first_failed, lost=lost, elapsed=elapsed,
        )
    finally:
        await close_all(bots)


# ==============================================================================
# KỊCH BẢN 2 — ĐỘ TẢI TRONG CÙNG 1 PHÒNG ĐẤU GIÁ
# ==============================================================================

async def scenario_room(host: str, port: int, room_bots: int, room_bids: int, prefix: str = "sr"):
    print(f"\n[2/4] KỊCH BẢN ROOM — {room_bots} bot cùng 1 phòng, {room_bids} lượt cạnh tranh BID")
    bots: list[AsyncBot] = []
    admin = AsyncBot(host, port, f"{prefix}_admin")
    bots.append(admin)
    bid_lats: list[float] = []
    join_lats: list[float] = []
    dep_lats: list[float] = []
    bid_ok = 0
    bid_conflict = 0
    unexpected_err = 0

    try:
        await admin.connect()
        resp, _, _ = await admin.cmd("LOGIN\tadmin\tadmin123")
        assert resp.startswith("OK\tLOGIN\t"), resp

        # Tạo 80% BIDDER + 20% SPECTATOR (ít nhất 2 BIDDER) — đăng nhập TRƯỚC khi tạo phiên
        n_bidders = max(2, int(room_bots * 0.8))
        bidders: list[AsyncBot] = []
        spectators: list[AsyncBot] = []
        ts_tag = int(time.time() * 1000) % 1000000

        async def connect_and_login(idx: int):
            b = AsyncBot(host, port, f"{prefix}_{idx}")
            await b.connect()
            uname = f"{prefix}_{ts_tag}_{idx}"
            phone = f"08{(ts_tag % 1000):03d}{idx:05d}"
            await b.register_and_login(uname, phone, f"{uname}@load.test")
            if idx < n_bidders:
                bidders.append(b)
            else:
                spectators.append(b)
            bots.append(b)

        # Kết nối/đăng ký theo lô để tránh spike giả lúc khởi tạo
        batch = 25
        for start in range(0, room_bots, batch):
            await asyncio.gather(*(connect_and_login(i) for i in range(start, min(room_bots, start + batch))))

        open_ms = int(time.time() * 1000) + max(1800, n_bidders * 10)
        code = f"SR{int(time.time()) % 100000}"
        r_cr, _, _ = await admin.cmd(make_create_cmd(code, open_ms, start_price=10000, step=1000))
        assert r_cr.startswith("OK\tCREATE\t"), r_cr
        sid = int(r_cr.split("\t")[2])

        async def deposit_one(b: AsyncBot):
            rd, _, dlat = await b.cmd(f"DEPOSIT\t{sid}")
            assert rd.startswith("OK\tDEPOSIT\t"), f"{b.username}: {rd}"
            dep_lats.append(dlat)

        for start in range(0, len(bidders), 25):
            await asyncio.gather(*(deposit_one(b) for b in bidders[start:start + 25]))

        # Đợi đúng giờ mở phiên ST_ACTIVE
        wait_open = max(0.05, (open_ms / 1000.0) - time.time() + 0.35)
        await asyncio.sleep(wait_open)

        # Toàn bộ bot (gồm cả admin SPECTATOR) cùng JOIN 1 phòng
        all_in_room = [admin, *bidders, *spectators]

        async def join_one(b: AsyncBot, expect_role: str):
            rj, _, jlat = await b.cmd(f"JOIN\t{sid}")
            assert rj.startswith(f"OK\tJOIN\t{sid}\t{expect_role}\t"), f"{b.name}: {rj}"
            b.joined_sid = sid
            b.room_start_price = 10000
            b.room_step = 1000
            join_lats.append(jlat)

        await asyncio.gather(
            join_one(admin, "SPECTATOR"),
            *(join_one(b, "BIDDER") for b in bidders),
            *(join_one(b, "SPECTATOR") for b in spectators),
        )
        await asyncio.sleep(0.25)  # Cho EVT ROOM + FEED ban đầu lắng xuống

        # Bắn cạnh tranh room_bids lượt BID đồng thời qua semaphore (12 bot cùng bắn/thời điểm)
        sem = asyncio.Semaphore(12)
        counter_lock = asyncio.Lock()
        shared_price = 0
        shared_leader = "-"
        t_bid_start = time.monotonic()

        async def fire_bid(seq: int):
            nonlocal bid_ok, bid_conflict, unexpected_err, shared_price, shared_leader
            b = bidders[seq % len(bidders)]
            async with sem:
                async with counter_lock:
                    base_p = max(b.latest_price, shared_price)
                    cur_leader = shared_leader
                if cur_leader == b.username:
                    # Đổi nhanh sang bidder khác để tránh tự tố giá liên tục
                    b = bidders[(seq + 1) % len(bidders)]
                amount = 10000 if base_p == 0 else base_p + 1000
                rb, _, blat = await b.cmd(f"BID\t{sid}\t{amount}")
                bid_lats.append(blat)
                if rb.startswith("OK\tBID\t"):
                    bid_ok += 1
                    async with counter_lock:
                        if amount >= shared_price:
                            shared_price = amount
                            shared_leader = b.username
                elif "\t409\t" in rb or "\t422\t" in rb:
                    bid_conflict += 1
                else:
                    unexpected_err += 1

        await asyncio.gather(*(fire_bid(i) for i in range(room_bids)))
        bid_elapsed = time.monotonic() - t_bid_start
        await asyncio.sleep(0.6)  # Đợi broadcast đến đủ mọi bot ở tải lớn

        # Kiểm tra đồng bộ giá cuối & leader trên 100% bot trong phòng
        expected_p = max(b.latest_price for b in all_in_room)
        synced = sum(1 for b in all_in_room if b.latest_price == expected_p and b.latest_leader == shared_leader)
        total_room_ev = sum(b.evt_room for b in all_in_room)
        total_feed_ev = sum(b.evt_feed for b in all_in_room)
        total_outbid_ev = sum(b.evt_outbid for b in all_in_room)
        total_ev = total_room_ev + total_feed_ev + total_outbid_ev
        lost = sum(1 for b in all_in_room if b.error is not None)
        wrong_room = sum(b.wrong_room_events for b in all_in_room)

        print(f"  - Thành viên trong phòng: {len(all_in_room)} ({len(bidders)} BIDDER, {len(spectators) + 1} SPECTATOR)")
        print(f"  - Kết quả BID: ok={bid_ok}, conflict(409/422)={bid_conflict}, unexpected_err={unexpected_err}")
        print(f"  - Tổng event nhận: {total_ev} (ROOM={total_room_ev}, FEED={total_feed_ev}, OUTBID={total_outbid_ev}) — {total_ev / max(0.01, bid_elapsed):.0f} evt/s")
        print(f"  - Đồng bộ cuối phòng: {synced}/{len(all_in_room)} bot cùng price={expected_p}, leader={shared_leader}")
        print(f"  - Rớt kết nối: {lost} | Lọt sự kiện sai phòng: {wrong_room}")
        print(f"  - Độ trễ DEPOSIT: {fmt_lat(dep_lats)}")
        print(f"  - Độ trễ JOIN:    {fmt_lat(join_lats)}")
        print(f"  - Độ trễ BID:     {fmt_lat(bid_lats)}")

        return dict(
            scenario="room", in_room=len(all_in_room), bid_ok=bid_ok,
            bid_conflict=bid_conflict, unexpected_err=unexpected_err,
            total_ev=total_ev, synced=synced, lost=lost, wrong_room=wrong_room,
            bid_p95=percentile(bid_lats, 95),
        )
    finally:
        await close_all(bots)


# ==============================================================================
# KỊCH BẢN 3 — ĐỘ TẢI NHIỀU PHÒNG ĐẤU GIÁ MỞ SONG SONG
# ==============================================================================

async def scenario_multi(host: str, port: int, rooms: int, bots_per_room: int, bids_per_room: int, prefix: str = "mr"):
    total_bots = rooms * bots_per_room
    print(f"\n[3/4] KỊCH BẢN MULTI — {rooms} phòng mở song song × {bots_per_room} bot/phòng (= {total_bots} bot)")
    bots: list[AsyncBot] = []
    admin = AsyncBot(host, port, f"{prefix}_admin")
    bots.append(admin)

    create_lats: list[float] = []
    dep_lats: list[float] = []
    join_lats: list[float] = []
    bid_lats: list[float] = []
    bid_ok = 0
    bid_conflict = 0
    unexpected_err = 0

    try:
        await admin.connect()
        resp, _, _ = await admin.cmd("LOGIN\tadmin\tadmin123")
        assert resp.startswith("OK\tLOGIN\t"), resp

        ts_tag = int(time.time() * 1000) % 1000000
        n_bidders_per_room = max(2, int(bots_per_room * 0.8))
        raw_groups: list[tuple[list[AsyncBot], list[AsyncBot]]] = [([], []) for _ in range(rooms)]

        # Bước 1: Kết nối & REGISTER/LOGIN toàn bộ bot TRƯỚC khi mở hẹn giờ CREATE
        async def connect_member(r_idx: int, m_idx: int):
            b = AsyncBot(host, port, f"{prefix}_r{r_idx}_{m_idx}")
            await b.connect()
            uname = f"{prefix}_{ts_tag}_{r_idx}_{m_idx}"
            phone = f"07{r_idx:03d}{m_idx:03d}{(ts_tag % 100):02d}"
            await b.register_and_login(uname, phone, f"{uname}@load.test")
            if m_idx < n_bidders_per_room:
                raw_groups[r_idx][0].append(b)
            else:
                raw_groups[r_idx][1].append(b)
            bots.append(b)

        tasks = [(r, m) for r in range(rooms) for m in range(bots_per_room)]
        for start in range(0, len(tasks), 25):
            await asyncio.gather(*(connect_member(r, m) for r, m in tasks[start:start + 25]))

        # Bước 2: Tạo toàn bộ phòng với thời gian chờ đủ để toàn bộ BIDDER kịp nộp cọc
        total_bidders = sum(len(bds) for bds, _ in raw_groups)
        open_ms = int(time.time() * 1000) + max(2000, rooms * 15 + total_bidders * 10)
        sids: list[int] = []
        for r in range(rooms):
            r_cr, _, clat = await admin.cmd(make_create_cmd(f"M{ts_tag % 1000}R{r}", open_ms, 10000, 1000))
            assert r_cr.startswith("OK\tCREATE\t"), f"room {r}: {r_cr}"
            create_lats.append(clat)
            sids.append(int(r_cr.split("\t")[2]))

        # Đo LIST với số lượng phòng lớn
        _, list_items, list_lat = await admin.cmd("LIST")

        room_groups: dict[int, tuple[list[AsyncBot], list[AsyncBot]]] = {
            sids[r]: raw_groups[r] for r in range(rooms)
        }

        async def deposit_member(sid: int, b: AsyncBot):
            rd, _, dlat = await b.cmd(f"DEPOSIT\t{sid}")
            assert rd.startswith("OK\tDEPOSIT\t"), f"{b.username}: {rd}"
            dep_lats.append(dlat)

        dep_tasks = [(sid, b) for sid, (bds, _) in room_groups.items() for b in bds]
        for start in range(0, len(dep_tasks), 25):
            await asyncio.gather(*(deposit_member(sid, b) for sid, b in dep_tasks[start:start + 25]))

        wait_open = max(0.05, (open_ms / 1000.0) - time.time() + 0.4)
        await asyncio.sleep(wait_open)

        async def join_room(sid: int, b: AsyncBot, role: str):
            rj, _, jlat = await b.cmd(f"JOIN\t{sid}")
            assert rj.startswith(f"OK\tJOIN\t{sid}\t{role}\t"), f"{b.name}: {rj}"
            b.joined_sid = sid
            join_lats.append(jlat)

        join_coros = []
        for sid, (bds, sps) in room_groups.items():
            join_coros.extend(join_room(sid, b, "BIDDER") for b in bds)
            join_coros.extend(join_room(sid, b, "SPECTATOR") for b in sps)
        await asyncio.gather(*join_coros)

        async def run_one_room(sid: int, bds: list[AsyncBot]):
            nonlocal bid_ok, bid_conflict, unexpected_err
            cur_price = 0
            cur_leader = ""
            for step_i in range(bids_per_room):
                b = bds[step_i % len(bds)]
                if b.username == cur_leader:
                    b = bds[(step_i + 1) % len(bds)]
                amount = 10000 if cur_price == 0 else cur_price + 1000
                rb, _, blat = await b.cmd(f"BID\t{sid}\t{amount}")
                bid_lats.append(blat)
                if rb.startswith("OK\tBID\t"):
                    bid_ok += 1
                    cur_price = amount
                    cur_leader = b.username
                elif "\t409\t" in rb or "\t422\t" in rb:
                    bid_conflict += 1
                else:
                    unexpected_err += 1

        t_run = time.monotonic()
        await asyncio.gather(*(run_one_room(sid, bds) for sid, (bds, _) in room_groups.items()))
        run_elapsed = time.monotonic() - t_run
        await asyncio.sleep(0.3)

        lost = sum(1 for b in bots if b.error is not None)
        wrong_room = sum(b.wrong_room_events for b in bots)
        total_ev = sum(b.total_events for b in bots)

        print(f"  - Số phòng mở đồng thời: {rooms} (LIST trả {len(list_items)} dòng, trễ {list_lat:.1f}ms)")
        print(f"  - Tổng bot hoạt động: {total_bots} | Rớt kết nối: {lost} | Sai phòng: {wrong_room}")
        print(f"  - Tổng BID: ok={bid_ok}, conflict={bid_conflict}, unexpected_err={unexpected_err} ({bid_ok / max(0.01, run_elapsed):.0f} bid/s)")
        print(f"  - Tổng sự kiện đẩy tới các phòng: {total_ev}")
        print(f"  - Độ trễ CREATE:  {fmt_lat(create_lats)}")
        print(f"  - Độ trễ DEPOSIT: {fmt_lat(dep_lats)}")
        print(f"  - Độ trễ JOIN:    {fmt_lat(join_lats)}")
        print(f"  - Độ trễ BID:     {fmt_lat(bid_lats)}")

        return dict(
            scenario="multi", rooms=rooms, total_bots=total_bots,
            bid_ok=bid_ok, unexpected_err=unexpected_err,
            lost=lost, wrong_room=wrong_room, list_ms=list_lat,
        )
    finally:
        await close_all(bots)


# ==============================================================================
# KỊCH BẢN 4 — ĐO TRẦN SỐ PHÒNG ĐẤU GIÁ (MAX_SESSIONS)
# ==============================================================================

async def scenario_limits(host: str, port: int, target_sessions: int = 520):
    print(f"\n[4/4] KỊCH BẢN LIMITS — Dò trần số phòng mở đồng thời (thử tạo {target_sessions} phiên)")
    admin = AsyncBot(host, port, "lim_admin")
    try:
        await admin.connect()
        resp, _, _ = await admin.cmd("LOGIN\tadmin\tadmin123")
        assert resp.startswith("OK\tLOGIN\t"), resp

        future_ms = int(time.time() * 1000) + 300_000
        created = 0
        limit_err = ""
        create_lats: list[float] = []
        t0 = time.monotonic()

        for i in range(1, target_sessions + 1):
            r_cr, _, clat = await admin.cmd(make_create_cmd(f"LIM{i}", future_ms, 10000, 1000))
            if r_cr.startswith("OK\tCREATE\t"):
                created += 1
                create_lats.append(clat)
            else:
                limit_err = f"#{i}: {r_cr}"
                break

        _, list_items, list_lat = await admin.cmd("LIST")
        elapsed = time.monotonic() - t0
        print(f"  - Số phòng tạo tối đa thành công: {created} (LIST trả {len(list_items)} dòng, trễ {list_lat:.1f}ms)")
        print(f"  - Điểm chạm trần: {limit_err or 'Chưa chạm trần'}")
        print(f"  - Độ trễ CREATE: {fmt_lat(create_lats)} | Tổng thời gian: {elapsed:.2f}s")
        return dict(
            scenario="limits", created=created, limit_err=limit_err,
            list_count=len(list_items), list_ms=list_lat,
        )
    finally:
        await admin.close()


async def run_all(args):
    is_external = args.host is not None
    results = []

    def _get_ctx():
        if is_external:
            @contextmanager
            def _ext():
                yield args.host, args.port
            return _ext()
        return managed_server(args.db)

    wanted = ["conn", "room", "multi", "limits"] if args.scenario == "all" else [args.scenario]
    if is_external and args.scenario == "all" and not args.allow_external_limits:
        wanted.remove("limits")
        print("[NOTE] Bỏ qua kịch bản `limits` trên server bên ngoài để tránh làm đầy DB thật (thêm --allow-external-limits nếu muốn chạy).")

    for sc in wanted:
        with _get_ctx() as (host, port):
            if sc == "conn":
                results.append(await scenario_conn(host, port, args.conn_clients, args.hold_sec))
            elif sc == "room":
                results.append(await scenario_room(host, port, args.room_bots, args.room_bids))
            elif sc == "multi":
                results.append(await scenario_multi(host, port, args.rooms, args.bots_per_room, args.bids_per_room))
            elif sc == "limits":
                results.append(await scenario_limits(host, port))

    print("\n================ TỔNG KẾT ĐỘ TẢI ================")
    print("Giới hạn cấu hình trong server: MAX_CLIENTS=1000 | FD_SETSIZE=1024 | MAX_USERS=1024 | MAX_SESSIONS=512 | MAX_PARTS=4096")
    failed = False
    for r in results:
        sc = r["scenario"]
        if sc == "conn":
            ok = r["lost"] == 0
            print(f"  [{'PASS' if ok else 'FAIL'}] CONN   : peak={r['peak']}/{r['max_clients']} | first_failed={r['first_failed']} | lost={r['lost']}")
            if not ok:
                failed = True
        elif sc == "room":
            ok = (r["unexpected_err"] == 0 and r["lost"] == 0 and r["wrong_room"] == 0 and r["synced"] == r["in_room"])
            print(f"  [{'PASS' if ok else 'FAIL'}] ROOM   : {r['in_room']} bot | bid_ok={r['bid_ok']} | evt={r['total_ev']} | sync={r['synced']}/{r['in_room']} | p95={r['bid_p95']:.1f}ms")
            if not ok:
                failed = True
        elif sc == "multi":
            ok = (r["unexpected_err"] == 0 and r["lost"] == 0 and r["wrong_room"] == 0)
            print(f"  [{'PASS' if ok else 'FAIL'}] MULTI  : {r['rooms']} phòng × {r['total_bots']//r['rooms']} bot ({r['total_bots']} bot) | bid_ok={r['bid_ok']} | LIST={r['list_ms']:.1f}ms | lost={r['lost']} | wrong_room={r['wrong_room']}")
            if not ok:
                failed = True
        elif sc == "limits":
            ok = (r["created"] == r["list_count"] and r["created"] > 0)
            print(f"  [{'PASS' if ok else 'FAIL'}] LIMITS : max_sessions={r['created']} | LIST={r['list_ms']:.1f}ms | stop={r['limit_err']}")
            if not ok:
                failed = True
    print("=================================================")
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description="Bot kiểm thử độ tải đa kịch bản cho hệ thống đấu giá")
    parser.add_argument("--profile", choices=tuple(PROFILES.keys()), default="quick",
                        help="Mức tải mẫu: quick (mặc định), standard, heavy")
    parser.add_argument("--scenario", choices=("all", "conn", "room", "multi", "limits"), default="all",
                        help="Chọn kịch bản cần chạy")
    parser.add_argument("--host", default=None, help="IP server có sẵn (bỏ trống sẽ tự khởi chạy server tạm)")
    parser.add_argument("--port", type=int, default=5500, help="Cổng server có sẵn khi dùng --host")
    parser.add_argument("--db", default=DEFAULT_DB, help="Đường dẫn DB tạm khi tự khởi chạy server")
    parser.add_argument("--allow-external-limits", action="store_true",
                        help="Cho phép chạy kịch bản limits (tạo 512 phiên) trên server bên ngoài")

    parser.add_argument("--conn-clients", type=int, default=None)
    parser.add_argument("--hold-sec", type=float, default=None)
    parser.add_argument("--room-bots", type=int, default=None)
    parser.add_argument("--room-bids", type=int, default=None)
    parser.add_argument("--rooms", type=int, default=None)
    parser.add_argument("--bots-per-room", type=int, default=None)
    parser.add_argument("--bids-per-room", type=int, default=None)
    args = parser.parse_args()

    prof = PROFILES[args.profile]
    for k, v in prof.items():
        if getattr(args, k) is None:
            setattr(args, k, v)

    return asyncio.run(run_all(args))


if __name__ == "__main__":
    raise SystemExit(main())
