#!/usr/bin/env python3
"""Script đo chịu tải và đồng thời cho module đấu giá thời gian thực (src/server/auction.c).

Tác giả: Nguyễn Khắc Thanh Liêm (20235764) — Nhóm 11.

Khác với scripts/load_test.py (chỉ giữ kết nối TCP rỗi bằng PING/PONG), script này
giả lập quy trình đấu giá thật với nhiều client đồng thời trong cùng 1 phòng để đo
hiệu năng thực tế của vòng lặp select() + transaction SQLite + TCP fan-out broadcast.

Mỗi mức tải N client (gồm B Bidder nộp cọc + S Spectator chỉ xem) chạy qua 3 pha:
  1. Đua giá đồng thời (Concurrent Bid Storm & Broadcast Fan-out):
     K Bidder bắn cùng 1 mức giá min_bid tại cùng 1 thời điểm qua R đợt liên tiếp.
     - Kiểm tra 0 lỗi race condition (mỗi đợt đúng 1 OK BID và K-1 ERR 422).
     - Đo thông lượng (Bids/s, rounds/s) và độ trễ phản hồi lệnh (Avg/p95/Max ms).
     - Đo độ trễ TCP broadcast fan-out tới client cuối cùng trong N người, tỉ lệ mất
       gói EVT ROOM (phải 0%) và xác nhận người dẫn đầu cũ nhận đủ EVT OUTBID.
  2. Cô lập lỗi mạng giữa vòng broadcast (Fault Isolation):
     Đột ngột ngắt cứng D% socket không dẫn đầu (không gửi LEAVE), rồi chạy thêm 3 đợt
     đua giá để chứng minh send_line_fd()/send_to_user() cô lập socket lỗi mà không làm
     treo hay mất gói của các client khỏe mạnh còn lại (phải đạt 100% delivery).
  3. Đua Mua ngay đồng thời (Concurrent BUYNOW Race):
     K Bidder đang sống cùng bấm BUYNOW 1 lúc.
     - Kiểm tra đúng 1 người thắng (OK BUYNOW + EVT WIN), K-1 người bị chặn 409.
     - Kiểm tra 100% client còn sống nhận EVT ENDED và 100% Bidder thua nhận EVT REFUND.
     - Người thắng gửi CONFIRM để đóng sạch trạng thái ST_PENDING trước khi sang mức tiếp theo.

Cách chạy mẫu (khuyên dùng DB riêng trong /tmp để tránh làm bẩn data/auction.db):
  Terminal 1 (server):
    rm -f /tmp/load_auction.db* && ./auction_server 5590 /tmp/load_auction.db
  Terminal 2 (đo tải nhiều mức):
    python3 scripts/auction_load_test.py 127.0.0.1 5590 --levels 50,100,200,400,900
  Hoặc đo nhanh 1 mức duy nhất:
    python3 scripts/auction_load_test.py 127.0.0.1 5590 --clients 200 --bidders 30 --storm 10 --rounds 15
"""

import argparse
import asyncio
import math
import random
import statistics
import sys
import time
from dataclasses import dataclass
from typing import Dict, List, Optional, Tuple


def percentile(values: List[float], pct: float) -> float:
    """Tính phân vị thứ pct (ví dụ p95) của danh sách mẫu độ trễ (ms).

    Cách chạy: sắp xếp tăng dần danh sách values và lấy phần tử tại vị trí
    ceil(N * pct / 100) - 1; trả về 0.0 nếu danh sách rỗng.
    """
    if not values:
        return 0.0
    ordered = sorted(values)
    idx = min(len(ordered) - 1, max(0, math.ceil(len(ordered) * pct / 100.0) - 1))
    return ordered[idx]


class BotClient:
    """Client TCP bất đồng bộ (asyncio) giả lập 1 người dùng nói giao thức tab/newline.

    Vai trò trong bài test tải:
    - Mỗi BotClient mở 1 kết nối TCP riêng tới auction_server, chạy song song 2 tác vụ nền:
      + _read_loop(): đọc liên tục mọi dòng từ server, tách phản hồi lệnh (OK/ERR) với
        sự kiện đẩy thời gian thực (EVT ROOM/FEED/OUTBID/ENDED/WIN/REFUND).
      + _ping_loop(): tự gửi PING mỗi 10 giây để không bị tick_idle() ngắt sau 30 giây.
    - Ghi lại chính xác mốc thời gian (time.monotonic) nhận từng sự kiện EVT để tính độ trễ
      TCP broadcast fan-out và tỉ lệ mất gói.
    """

    def __init__(self, idx: int, username: str, password: str, host: str, port: int, timeout: float):
        """Khởi tạo thông tin tài khoản giả lập và các bảng theo dõi sự kiện EVT."""
        self.idx = idx
        self.username = username
        self.password = password
        self.phone = f"09{idx:08d}"
        self.email = f"{username}@load.test"
        self.host = host
        self.port = port
        self.timeout = timeout

        self.reader: Optional[asyncio.StreamReader] = None
        self.writer: Optional[asyncio.StreamWriter] = None
        self._reader_task: Optional[asyncio.Task[None]] = None
        self._ping_task: Optional[asyncio.Task[None]] = None
        self._cmd_lock = asyncio.Lock()
        self._pending: Optional[asyncio.Future[List[str]]] = None

        self.alive = False
        self.dropped_error: Optional[str] = None
        self.uid: int = -1

        # Lưu mốc thời gian nhận từng sự kiện để kiểm tra delivery và tính độ trễ fan-out
        self.room_events: Dict[Tuple[int, int], float] = {}
        self.outbid_events: Dict[Tuple[int, int], str] = {}
        self.ended_events: Dict[int, float] = {}
        self.win_events: Dict[int, float] = {}
        self.refund_events: Dict[int, float] = {}
        self.feed_count: Dict[int, int] = {}

        # Cờ asyncio.Event để bài test chờ đúng lúc bot nhận đủ EVT cần kiểm tra
        self._room_waiters: Dict[Tuple[int, int], asyncio.Event] = {}
        self._ended_waiters: Dict[int, asyncio.Event] = {}
        self._win_waiters: Dict[int, asyncio.Event] = {}
        self._refund_waiters: Dict[int, asyncio.Event] = {}

    async def connect(self) -> None:
        """Mở kết nối TCP tới server và khởi chạy 2 tác vụ nền đọc gói tin & gửi PING."""
        self.reader, self.writer = await asyncio.wait_for(
            asyncio.open_connection(self.host, self.port), timeout=self.timeout
        )
        self.alive = True
        self.dropped_error = None
        self._reader_task = asyncio.create_task(self._read_loop())
        self._ping_task = asyncio.create_task(self._ping_loop())

    async def _ping_loop(self) -> None:
        """Gửi heartbeat PING định kỳ mỗi 10s (kèm trễ ngẫu nhiên ban đầu 1..5s để tránh dồn nhịp)."""
        try:
            await asyncio.sleep(random.uniform(1.0, 5.0))
            while self.alive and self.writer is not None:
                self.writer.write(b"PING\n")
                await asyncio.wait_for(self.writer.drain(), timeout=self.timeout)
                await asyncio.sleep(10.0)
        except asyncio.CancelledError:
            raise
        except (OSError, ConnectionError, asyncio.TimeoutError):
            pass

    async def _read_loop(self) -> None:
        """Đọc từng dòng TCP từ server: đẩy EVT vào _handle_evt(), trả OK/ERR về lệnh đang chờ.

        Cách chạy:
        - Bỏ qua dòng rỗng và PONG (heartbeat).
        - Nếu dòng bắt đầu bằng EVT: ghi nhận thời điểm nhận sự kiện và đánh thức waiter.
        - Nếu dòng bắt đầu bằng OK/ERR: hoàn thành Future của lệnh cmd() đang đợi phản hồi.
        - Nếu server đóng kết nối hoặc lỗi socket: đánh dấu alive=False và báo lỗi cho lệnh đang chờ.
        """
        assert self.reader is not None
        try:
            while True:
                raw = await self.reader.readline()
                if not raw:
                    raise ConnectionError("server closed connection")
                now = time.monotonic()
                line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
                if not line or line == "PONG":
                    continue
                parts = line.split("\t")
                kind = parts[0]

                if kind == "EVT":
                    self._handle_evt(parts, now)
                elif kind in ("OK", "ERR"):
                    if self._pending is not None and not self._pending.done():
                        self._pending.set_result(parts)
                # Các dòng ITEM (ví dụ từ LIST) không dùng trong bài đo tải này nên bỏ qua.
        except asyncio.CancelledError:
            raise
        except Exception as exc:
            self.alive = False
            self.dropped_error = str(exc) or type(exc).__name__
            if self._pending is not None and not self._pending.done():
                self._pending.set_exception(ConnectionError(self.dropped_error))

    def _handle_evt(self, parts: List[str], now: float) -> None:
        """Phân loại 6 sự kiện EVT do auction.c đẩy xuống và đánh thức tác vụ đang chờ kiểm chứng."""
        if len(parts) < 3:
            return
        ev = parts[1]
        if ev == "ROOM" and len(parts) >= 4:
            # EVT ROOM <sid> <price> <leader> <end_ms> <server_time_ms> <ext>
            key = (int(parts[2]), int(parts[3]))
            self.room_events[key] = now
            waiter = self._room_waiters.get(key)
            if waiter:
                waiter.set()
        elif ev == "FEED":
            # EVT FEED <sid> <ts_ms> <evType> <user> <detail>
            sid = int(parts[2])
            self.feed_count[sid] = self.feed_count.get(sid, 0) + 1
        elif ev == "OUTBID" and len(parts) >= 5:
            # EVT OUTBID <sid> <new_price> <new_leader>
            self.outbid_events[(int(parts[2]), int(parts[3]))] = parts[4]
        elif ev == "ENDED":
            # EVT ENDED <sid> <result> <winner> <final_price>
            sid = int(parts[2])
            self.ended_events[sid] = now
            waiter = self._ended_waiters.get(sid)
            if waiter:
                waiter.set()
        elif ev == "WIN":
            # EVT WIN <sid> <final_price> <deposit> <pay_remain> <deadline> <now>
            sid = int(parts[2])
            self.win_events[sid] = now
            waiter = self._win_waiters.get(sid)
            if waiter:
                waiter.set()
        elif ev == "REFUND":
            # EVT REFUND <sid> <deposit>
            sid = int(parts[2])
            self.refund_events[sid] = now
            waiter = self._refund_waiters.get(sid)
            if waiter:
                waiter.set()

    async def cmd(self, *fields: object) -> Tuple[List[str], float]:
        """Gửi 1 dòng lệnh phân tách bằng '\\t', chờ phản hồi OK/ERR và đo thời gian RTT (ms)."""
        async with self._cmd_lock:
            if not self.alive or self.writer is None:
                raise ConnectionError(self.dropped_error or "not connected")
            loop = asyncio.get_running_loop()
            self._pending = loop.create_future()
            payload = ("\t".join(str(x) for x in fields) + "\n").encode("utf-8")
            t0 = time.monotonic()
            self.writer.write(payload)
            await asyncio.wait_for(self.writer.drain(), timeout=self.timeout)
            resp = await asyncio.wait_for(self._pending, timeout=self.timeout)
            rtt_ms = (time.monotonic() - t0) * 1000.0
            self._pending = None
            return resp, rtt_ms

    async def register_and_login(self) -> None:
        """Đăng ký tài khoản bot (bỏ qua 409 nếu DB test đã có sẵn từ lần chạy trước) rồi LOGIN."""
        resp, _ = await self.cmd("REGISTER", self.username, self.password, self.phone, self.email)
        if resp[0] == "ERR" and len(resp) >= 3 and resp[2] != "409":
            raise RuntimeError(f"REGISTER thất bại cho {self.username}: {' '.join(resp)}")
        resp, _ = await self.cmd("LOGIN", self.username, self.password)
        if resp[0] != "OK":
            raise RuntimeError(f"LOGIN thất bại cho {self.username}: {' '.join(resp)}")
        self.uid = int(resp[2])

    async def wait_room_price(self, sid: int, price: int, timeout: float) -> Optional[float]:
        """Chờ bot nhận EVT ROOM ứng với (sid, price); trả về thời điểm nhận hoặc None nếu quá hạn."""
        key = (sid, price)
        if key in self.room_events:
            return self.room_events[key]
        ev = self._room_waiters.setdefault(key, asyncio.Event())
        try:
            await asyncio.wait_for(ev.wait(), timeout=timeout)
            return self.room_events.get(key)
        except asyncio.TimeoutError:
            return None

    async def wait_ended(self, sid: int, timeout: float) -> Optional[float]:
        """Chờ bot nhận EVT ENDED của phiên sid (dùng kiểm chứng broadcast chốt phiên)."""
        if sid in self.ended_events:
            return self.ended_events[sid]
        ev = self._ended_waiters.setdefault(sid, asyncio.Event())
        try:
            await asyncio.wait_for(ev.wait(), timeout=timeout)
            return self.ended_events.get(sid)
        except asyncio.TimeoutError:
            return None

    async def wait_win(self, sid: int, timeout: float) -> Optional[float]:
        """Chờ người thắng nhận EVT WIN của phiên sid trước khi gửi CONFIRM."""
        if sid in self.win_events:
            return self.win_events[sid]
        ev = self._win_waiters.setdefault(sid, asyncio.Event())
        try:
            await asyncio.wait_for(ev.wait(), timeout=timeout)
            return self.win_events.get(sid)
        except asyncio.TimeoutError:
            return None

    async def wait_refund(self, sid: int, timeout: float) -> Optional[float]:
        """Chờ Bidder thua nhận EVT REFUND của phiên sid (kiểm chứng hoàn cọc hàng loạt)."""
        if sid in self.refund_events:
            return self.refund_events[sid]
        ev = self._refund_waiters.setdefault(sid, asyncio.Event())
        try:
            await asyncio.wait_for(ev.wait(), timeout=timeout)
            return self.refund_events.get(sid)
        except asyncio.TimeoutError:
            return None

    def abort_abruptly(self) -> None:
        """Giả lập đứt mạng đột ngột: hủy transport TCP ngay lập tức (không LEAVE, không FIN)."""
        self.alive = False
        if self._ping_task:
            self._ping_task.cancel()
        if self._reader_task:
            self._reader_task.cancel()
        if self.writer is not None:
            transport = self.writer.transport
            if transport is not None:
                transport.abort()

    async def close(self) -> None:
        """Đóng kết nối TCP và hủy gọn 2 tác vụ nền khi kết thúc mức tải."""
        self.alive = False
        for task in (self._ping_task, self._reader_task):
            if task:
                task.cancel()
        if self.writer is not None:
            self.writer.close()
            try:
                await self.writer.wait_closed()
            except (OSError, ConnectionError):
                pass
        for task in (self._ping_task, self._reader_task):
            if task:
                try:
                    await task
                except (asyncio.CancelledError, Exception):
                    pass


@dataclass
class LevelReport:
    """Tổng hợp toàn bộ chỉ số đo được của 1 mức tải N client để in bảng báo cáo."""
    clients: int
    bidders: int
    spectators: int
    join_p95_ms: float
    rounds: int
    storm: int
    bid_throughput: float
    rounds_per_sec: float
    cmd_avg_ms: float
    cmd_p95_ms: float
    cmd_max_ms: float
    bcast_avg_ms: float
    bcast_p95_ms: float
    bcast_max_ms: float
    bcast_loss_pct: float
    race_errors: int
    outbid_ok: int
    outbid_expected: int
    fault_dropped: int
    fault_delivery_pct: float
    fault_bcast_max_ms: float
    buynow_ok: int
    buynow_409: int
    buynow_ended_pct: float
    buynow_refund_pct: float
    lost_clients: int


async def run_bid_round(
    sid: int,
    target_price: int,
    storm_bidders: List[BotClient],
    room_clients: List[BotClient],
    prev_leader: Optional[BotClient],
    timeout: float,
) -> Tuple[Optional[BotClient], List[float], float, int, int, int, bool]:
    """Thực thi 1 đợt đua giá đồng thời và đo độ trễ + kiểm tra tính đúng đắn.

    Test cái gì:
    - Tính tuần tự hóa của select() đơn luồng khi K Bidder cùng gửi BID <sid> <target_price>:
      chỉ đúng 1 Bidder được nhận OK BID, K-1 Bidder còn lại phải bị từ chối ERR 422.
    - Độ trễ TCP broadcast fan-out: thời gian từ lúc bắn lệnh đến khi client cuối cùng trong
      room_clients (toàn bộ N người đang ở phòng) nhận đủ EVT ROOM với mức giá mới.
    - Xác minh người dẫn đầu trước đó (prev_leader) nhận đúng EVT OUTBID đích danh.

    Cách chạy:
    1. Bắn đồng thời K lệnh BID qua asyncio.gather() và thu RTT + mã trả về của từng bot.
    2. Đếm số lệnh thắng (OK) và số lệnh bị từ chối đúng luật (ERR 422) -> ghi race_err nếu sai.
    3. Chờ tất cả client trong room_clients nhận EVT ROOM cho target_price -> tính fanout_ms.
    4. Nếu có prev_leader khác winner, kiểm tra prev_leader đã nhận EVT OUTBID hay chưa.
    """
    t_start = time.monotonic()

    async def _one_bid(bot: BotClient) -> Tuple[BotClient, List[str], float]:
        resp, rtt = await bot.cmd("BID", sid, target_price)
        return bot, resp, rtt

    results = await asyncio.gather(*(_one_bid(b) for b in storm_bidders), return_exceptions=True)

    rtts: List[float] = []
    winners: List[BotClient] = []
    err_422 = 0
    unexpected = 0

    for item in results:
        if isinstance(item, Exception):
            unexpected += 1
            continue
        bot, resp, rtt = item
        rtts.append(rtt)
        if resp[0] == "OK":
            winners.append(bot)
        elif resp[0] == "ERR" and len(resp) >= 3 and resp[2] == "422":
            err_422 += 1
        else:
            unexpected += 1

    # Đợt đua giá chỉ hợp lệ khi có đúng 1 người thắng và tất cả người còn lại nhận 422
    race_err = 0
    if len(winners) != 1 or err_422 != len(storm_bidders) - 1 or unexpected != 0:
        race_err = 1

    winner = winners[0] if winners else None

    # Đo thời điểm người nhận cuối cùng trong toàn phòng nhận được EVT ROOM (fan-out latency)
    bcast_times = await asyncio.gather(
        *(c.wait_room_price(sid, target_price, timeout) for c in room_clients)
    )
    received = [ts for ts in bcast_times if ts is not None]
    expected = len(room_clients)
    fanout_ms = ((max(received) - t_start) * 1000.0) if received else timeout * 1000.0

    # Kiểm tra EVT OUTBID gửi đích danh cho người vừa mất ngôi dẫn đầu (chờ tối đa 150ms)
    outbid_ok = True
    if prev_leader is not None and winner is not None and prev_leader.uid != winner.uid:
        deadline = time.monotonic() + 0.15
        while (sid, target_price) not in prev_leader.outbid_events and time.monotonic() < deadline:
            await asyncio.sleep(0.01)
        outbid_ok = prev_leader.outbid_events.get((sid, target_price)) == winner.username

    return winner, rtts, fanout_ms, len(received), expected, race_err, outbid_ok


async def wait_session_active(admin: BotClient, sid: int, timeout: float) -> None:
    """Hỏi DETAIL định kỳ mỗi 150ms cho tới khi tick_lobby() mở phiên sang ST_ACTIVE (status=1)."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        resp, _ = await admin.cmd("DETAIL", sid)
        if resp[0] == "OK" and len(resp) > 10 and int(resp[10]) == 1:
            return
        await asyncio.sleep(0.15)
    raise TimeoutError(f"Phiên #{sid} không chuyển sang ST_ACTIVE trong {timeout}s")


async def run_level(
    admin: BotClient,
    host: str,
    port: int,
    n_clients: int,
    n_bidders: int,
    storm_size: int,
    rounds: int,
    drop_pct: float,
    timeout: float,
    run_tag: str,
) -> LevelReport:
    """Chạy trọn vẹn 1 kịch bản đo tải cho N client trong cùng 1 phòng đấu giá.

    Test cái gì & chạy theo thứ tự 8 bước:
    1. Kết nối TCP + REGISTER/LOGIN N bot theo từng lô 50 kết nối (tránh sốc backlog OS).
    2. Admin tạo 1 phiên đấu giá mới với giá mua ngay = 10x khởi điểm (đủ biên cho tối đa 80 đợt BID).
    3. B Bidder nộp cọc đồng thời (DEPOSIT) khi phiên còn ST_UPCOMING.
    4. Chờ server tự mở phiên sang ST_ACTIVE qua wait_session_active().
    5. Toàn bộ N client gửi JOIN vào cùng 1 phòng (B BIDDER + S SPECTATOR).
    6. [Pha 1 - Bid Storm & Broadcast Fan-out]: chạy R đợt đua giá đồng thời (xoay vòng K Bidder),
       đo thông lượng Bids/s, Cmd RTT, Broadcast fan-out tới cả N người, tỉ lệ mất gói & OUTBID.
    7. [Pha 2 - Fault Isolation]: ngắt cứng đột ngột drop_pct% socket không dẫn đầu giữa phòng,
       chạy thêm 3 đợt BID để kiểm chứng các client còn sống vẫn nhận 100% broadcast không bị treo.
    8. [Pha 3 - Concurrent BUYNOW Race]: K Bidder sống cùng bắn BUYNOW 1 lúc -> xác minh đúng
       1 người thắng + EVT WIN, K-1 người nhận 409, 100% phòng nhận EVT ENDED, 100% Bidder thua
       nhận EVT REFUND, sau đó người thắng gửi CONFIRM để đóng sạch phiên.
    """
    n_bidders = max(2, min(n_bidders, n_clients))
    n_spectators = n_clients - n_bidders
    effective_storm = max(2, min(storm_size, n_bidders - 1)) if n_bidders >= 3 else n_bidders

    print(
        f"\n--- Mức tải N={n_clients} ({n_bidders} bidders + {n_spectators} spectators, "
        f"storm={effective_storm}, rounds={rounds}) ---",
        flush=True,
    )

    bots: List[BotClient] = [
        BotClient(i, f"bot_{i:04d}", "botpass123", host, port, timeout)
        for i in range(1, n_clients + 1)
    ]

    try:
        # Bước 1: Mở kết nối & đăng nhập theo từng lô 50 bot để tránh chạm trần backlog TCP
        batch = 50
        for start in range(0, len(bots), batch):
            chunk = bots[start : start + batch]
            await asyncio.gather(*(b.connect() for b in chunk))
            await asyncio.gather(*(b.register_and_login() for b in chunk))

        bidders = bots[:n_bidders]
        spectators = bots[n_bidders:]

        # Bước 2: Tạo phiên với khoảng chờ đủ rộng để B Bidder kịp nộp cọc khi phiên còn ST_UPCOMING
        start_price = 1_000_000
        step = 100_000
        # Giá mua ngay = 10x khởi điểm (chứa tối đa 89 bước giá trước khi chạm buy_price)
        buy_price = 10 * start_price
        deposit_window_ms = max(2500, n_bidders * 35)
        start_ms = int(time.time() * 1000) + deposit_window_ms
        code = f"LT_{run_tag}_{n_clients}"

        resp, _ = await admin.cmd(
            "CREATE", code, f"LoadTest N={n_clients}", "", "New", "VN", "",
            0, start_ms, start_price, step, buy_price, 20,
        )
        if resp[0] != "OK":
            raise RuntimeError(f"CREATE thất bại: {' '.join(resp)}")
        sid = int(resp[2])

        # Bước 3: Toàn bộ Bidder nộp cọc đồng thời trong giai đoạn ST_UPCOMING
        dep_results = await asyncio.gather(*(b.cmd("DEPOSIT", sid) for b in bidders))
        dep_fail = sum(1 for r, _ in dep_results if r[0] != "OK")
        if dep_fail:
            raise RuntimeError(f"{dep_fail}/{n_bidders} lệnh DEPOSIT thất bại (cần tăng thời gian chờ mở phiên?)")

        # Bước 4: Đợi server tự mở phiên sang ST_ACTIVE
        await wait_session_active(admin, sid, timeout=deposit_window_ms / 1000.0 + 5.0)

        # Bước 5: Toàn bộ N client gửi JOIN vào phòng
        join_rtts: List[float] = []
        for start in range(0, len(bots), batch):
            chunk = bots[start : start + batch]
            jres = await asyncio.gather(*(b.cmd("JOIN", sid) for b in chunk))
            for r, rtt in jres:
                if r[0] != "OK":
                    raise RuntimeError(f"JOIN thất bại: {' '.join(r)}")
                join_rtts.append(rtt)

        # Bước 6 (Pha 1): Đua giá đồng thời & đo độ trễ TCP broadcast fan-out tới N người
        cmd_rtts: List[float] = []
        bcast_fanouts: List[float] = []
        total_bcast_recv = 0
        total_bcast_exp = 0
        race_errors = 0
        outbid_ok_cnt = 0
        outbid_exp_cnt = 0

        cur_leader: Optional[BotClient] = None
        next_price = start_price
        t_storm_start = time.monotonic()

        for r_idx in range(rounds):
            eligible = [b for b in bidders if b is not cur_leader and b.alive]
            k = min(effective_storm, len(eligible))
            # Xoay vòng nhóm K Bidder qua từng đợt để tải phân bổ đều
            offset = (r_idx * k) % len(eligible)
            racers = (eligible[offset:] + eligible[:offset])[:k]

            winner, rtts, fanout_ms, recv_cnt, exp_cnt, r_err, ob_ok = await run_bid_round(
                sid, next_price, racers, bots, cur_leader, timeout
            )
            cmd_rtts.extend(rtts)
            bcast_fanouts.append(fanout_ms)
            total_bcast_recv += recv_cnt
            total_bcast_exp += exp_cnt
            race_errors += r_err
            if cur_leader is not None and winner is not None:
                outbid_exp_cnt += 1
                if ob_ok:
                    outbid_ok_cnt += 1
            if winner is not None:
                cur_leader = winner
                next_price += step

        storm_elapsed = max(0.001, time.monotonic() - t_storm_start)
        bid_throughput = len(cmd_rtts) / storm_elapsed
        rounds_per_sec = rounds / storm_elapsed

        # Bước 7 (Pha 2): Test cô lập lỗi — ngắt cứng đột ngột drop_pct% socket không giữ giá cao nhất
        fault_dropped = 0
        fault_recv = 0
        fault_exp = 0
        fault_bcast_max = 0.0
        alive_bots = list(bots)
        alive_bidders = list(bidders)

        if drop_pct > 0 and len(bots) >= 5:
            candidates = [b for b in spectators if b.alive] + [
                b for b in bidders if b is not cur_leader and b.alive
            ]
            target_drop = max(1, int(len(bots) * drop_pct / 100.0))
            # Luôn giữ lại tối thiểu 3 Bidder sống cho 3 đợt sau ngắt & pha đua BUYNOW
            max_bidder_drop = max(0, len(alive_bidders) - 3)
            to_drop: List[BotClient] = []
            bidder_dropped = 0
            for c in candidates:
                if len(to_drop) >= target_drop:
                    break
                if c in alive_bidders:
                    if bidder_dropped >= max_bidder_drop:
                        continue
                    bidder_dropped += 1
                to_drop.append(c)

            for c in to_drop:
                c.abort_abruptly()
            fault_dropped = len(to_drop)
            dropped_set = set(to_drop)
            alive_bots = [b for b in bots if b not in dropped_set]
            alive_bidders = [b for b in bidders if b not in dropped_set]
            await asyncio.sleep(0.15)

            # Bắn thêm 3 đợt BID để kiểm tra server cô lập socket hỏng và vẫn phát đủ cho các máy sống
            for _ in range(3):
                eligible = [b for b in alive_bidders if b is not cur_leader and b.alive]
                racers = eligible[: min(effective_storm, len(eligible))]
                if not racers:
                    break
                winner, _, fanout_ms, recv_cnt, exp_cnt, r_err, _ = await run_bid_round(
                    sid, next_price, racers, alive_bots, cur_leader, timeout
                )
                fault_recv += recv_cnt
                fault_exp += exp_cnt
                fault_bcast_max = max(fault_bcast_max, fanout_ms)
                race_errors += r_err
                if winner is not None:
                    cur_leader = winner
                    next_price += step

        # Bước 8 (Pha 3): Đua BUYNOW đồng thời — K Bidder cùng bấm Mua ngay 1 lúc
        bn_racers = [b for b in alive_bidders if b.alive][: min(effective_storm, len(alive_bidders))]

        async def _one_buynow(bot: BotClient) -> Tuple[BotClient, List[str]]:
            r, _ = await bot.cmd("BUYNOW", sid)
            return bot, r

        bn_results = await asyncio.gather(*(_one_buynow(b) for b in bn_racers), return_exceptions=True)
        bn_winners: List[BotClient] = []
        bn_409 = 0
        for item in bn_results:
            if isinstance(item, Exception):
                continue
            bot, r = item
            if r[0] == "OK":
                bn_winners.append(bot)
            elif r[0] == "ERR" and len(r) >= 3 and r[2] == "409":
                bn_409 += 1

        # Kiểm tra 100% client còn sống nhận EVT ENDED và 100% Bidder thua nhận EVT REFUND
        ended_times = await asyncio.gather(*(c.wait_ended(sid, timeout) for c in alive_bots))
        ended_ok = sum(1 for ts in ended_times if ts is not None)

        bn_winner = bn_winners[0] if bn_winners else None
        losing_bidders = [b for b in alive_bidders if b is not bn_winner and b.alive]
        refund_times = await asyncio.gather(*(b.wait_refund(sid, timeout) for b in losing_bidders))
        refund_ok = sum(1 for ts in refund_times if ts is not None)

        # Người thắng xác nhận giải để kết thúc sạch phiên (tránh vướng ST_PENDING ở mức tải kế tiếp)
        if bn_winner is not None:
            await bn_winner.wait_win(sid, timeout)
            await bn_winner.cmd("CONFIRM", sid)

        lost_clients = sum(1 for b in alive_bots if not b.alive)

        report = LevelReport(
            clients=n_clients,
            bidders=n_bidders,
            spectators=n_spectators,
            join_p95_ms=percentile(join_rtts, 95),
            rounds=rounds,
            storm=effective_storm,
            bid_throughput=bid_throughput,
            rounds_per_sec=rounds_per_sec,
            cmd_avg_ms=statistics.fmean(cmd_rtts) if cmd_rtts else 0.0,
            cmd_p95_ms=percentile(cmd_rtts, 95),
            cmd_max_ms=max(cmd_rtts) if cmd_rtts else 0.0,
            bcast_avg_ms=statistics.fmean(bcast_fanouts) if bcast_fanouts else 0.0,
            bcast_p95_ms=percentile(bcast_fanouts, 95),
            bcast_max_ms=max(bcast_fanouts) if bcast_fanouts else 0.0,
            bcast_loss_pct=(1.0 - total_bcast_recv / total_bcast_exp) * 100.0 if total_bcast_exp else 0.0,
            race_errors=race_errors,
            outbid_ok=outbid_ok_cnt,
            outbid_expected=outbid_exp_cnt,
            fault_dropped=fault_dropped,
            fault_delivery_pct=(fault_recv / fault_exp * 100.0) if fault_exp else 100.0,
            fault_bcast_max_ms=fault_bcast_max,
            buynow_ok=len(bn_winners),
            buynow_409=bn_409,
            buynow_ended_pct=(ended_ok / len(alive_bots) * 100.0) if alive_bots else 0.0,
            buynow_refund_pct=(refund_ok / len(losing_bidders) * 100.0) if losing_bidders else 100.0,
            lost_clients=lost_clients,
        )

        print(
            f"  [Đua BID]     {report.bid_throughput:6.1f} bids/s ({report.rounds_per_sec:.1f} đợt/s) | "
            f"Cmd RTT avg={report.cmd_avg_ms:.1f}ms p95={report.cmd_p95_ms:.1f}ms max={report.cmd_max_ms:.1f}ms | "
            f"RaceErr={report.race_errors}",
            flush=True,
        )
        print(
            f"  [Broadcast]   Fanout({n_clients} client) avg={report.bcast_avg_ms:.1f}ms "
            f"p95={report.bcast_p95_ms:.1f}ms max={report.bcast_max_ms:.1f}ms | "
            f"Mất gói={report.bcast_loss_pct:.2f}% | OUTBID={report.outbid_ok}/{report.outbid_expected}",
            flush=True,
        )
        if fault_dropped:
            print(
                f"  [Cô lập lỗi]  Ngắt đột ngột {fault_dropped} socket -> "
                f"Client khỏe nhận đủ={report.fault_delivery_pct:.1f}% (max fanout={report.fault_bcast_max_ms:.1f}ms)",
                flush=True,
            )
        print(
            f"  [Đua BUYNOW]  Thắng={report.buynow_ok}/1, Chặn 409={report.buynow_409}/{len(bn_racers)-1} | "
            f"ENDED={report.buynow_ended_pct:.1f}% | REFUND={report.buynow_refund_pct:.1f}% | "
            f"Rớt kết nối={report.lost_clients}",
            flush=True,
        )
        return report
    finally:
        await asyncio.gather(*(b.close() for b in bots), return_exceptions=True)


def print_summary_table(reports: List[LevelReport]) -> None:
    """In bảng tổng kết so sánh thông lượng, độ trễ broadcast và tỉ lệ lỗi qua tất cả các mức tải."""
    print("\n================ TỔNG KẾT ĐO CHỊU TẢI ĐẤU GIÁ ================")
    header = (
        f"{'Clients':>7} | {'Bids/s':>7} | {'Cmd p95':>8} | {'Bcast avg':>9} | "
        f"{'Bcast p95':>9} | {'Bcast max':>9} | {'Loss%':>6} | {'RaceErr':>7} | "
        f"{'Fault%':>6} | {'BN OK':>5}"
    )
    print(header)
    print("-" * len(header))
    for r in reports:
        print(
            f"{r.clients:>7} | {r.bid_throughput:>7.1f} | {r.cmd_p95_ms:>6.1f}ms | "
            f"{r.bcast_avg_ms:>7.1f}ms | {r.bcast_p95_ms:>7.1f}ms | {r.bcast_max_ms:>7.1f}ms | "
            f"{r.bcast_loss_pct:>5.1f}% | {r.race_errors:>7} | {r.fault_delivery_pct:>5.1f}% | "
            f"{r.buynow_ok:>3}/1"
        )
    print("=" * len(header))


def parse_levels(text: str) -> List[int]:
    """Phân tích chuỗi mức tải dạng '50,100,200' và kiểm tra giới hạn hợp lệ [3..950]."""
    vals = []
    for tok in text.split(","):
        tok = tok.strip()
        if not tok:
            continue
        n = int(tok)
        if n < 3 or n > 950:
            raise argparse.ArgumentTypeError("Mỗi mức tải phải nằm trong [3..950] (trần server MAX_CLIENTS=1000)")
        vals.append(n)
    if not vals:
        raise argparse.ArgumentTypeError("Danh sách --levels không được rỗng")
    return vals


async def async_main(args: argparse.Namespace) -> int:
    """Điều phối toàn bộ phiên đo tải: đăng nhập Admin, chạy lần lượt các mức tải và trả mã thoát.

    Trả về:
    - 0 nếu mọi mức tải đều đạt 0 race error, 0% mất gói, 100% cô lập lỗi, 1/1 người thắng BUYNOW.
    - 1 nếu có bất kỳ mức tải nào vi phạm tiêu chí đúng đắn/mất gói.
    - 2 nếu không kết nối hoặc đăng nhập Admin được vào server.
    """
    levels = [args.clients] if args.clients is not None else args.levels
    run_tag = str(int(time.time()))[-6:]

    admin = BotClient(0, args.admin_user, args.admin_pass, args.host, args.port, args.timeout)
    try:
        await admin.connect()
        resp, _ = await admin.cmd("LOGIN", args.admin_user, args.admin_pass)
        if resp[0] != "OK":
            raise RuntimeError(f"Đăng nhập Admin thất bại: {' '.join(resp)}")
    except Exception as exc:
        print(f"[LỖI] Không thể kết nối/đăng nhập Admin tới {args.host}:{args.port}: {exc}", file=sys.stderr)
        await admin.close()
        return 2

    reports: List[LevelReport] = []
    try:
        for lvl in levels:
            rep = await run_level(
                admin=admin,
                host=args.host,
                port=args.port,
                n_clients=lvl,
                n_bidders=args.bidders,
                storm_size=args.storm,
                rounds=args.rounds,
                drop_pct=args.drop_pct,
                timeout=args.timeout,
                run_tag=run_tag,
            )
            reports.append(rep)
    finally:
        await admin.close()

    if reports:
        print_summary_table(reports)

    failed = any(
        r.race_errors > 0
        or r.bcast_loss_pct > 0
        or r.buynow_ok != 1
        or r.lost_clients > 0
        or r.fault_delivery_pct < 100.0
        for r in reports
    )
    return 1 if failed else 0


def main() -> int:
    """Đọc tham số dòng lệnh (host, port, --levels, --clients, --bidders, --storm, --rounds) và chạy benchmark."""
    parser = argparse.ArgumentParser(
        description="Đo thông lượng đặt giá, độ trễ TCP fan-out broadcast, cô lập lỗi và đua lệnh BUYNOW."
    )
    parser.add_argument("host", nargs="?", default="127.0.0.1", help="Host/IP của server (mặc định: 127.0.0.1)")
    parser.add_argument("port", nargs="?", type=int, default=5500, help="Cổng TCP của server (mặc định: 5500)")
    parser.add_argument("--levels", type=parse_levels, default=[50, 100, 200],
                        help="Danh sách số client trong phòng cần đo, phân cách dấu phẩy (mặc định: 50,100,200)")
    parser.add_argument("--clients", type=int, default=None,
                        help="Chạy 1 mức số client duy nhất (ghi đè --levels)")
    parser.add_argument("--bidders", type=int, default=30,
                        help="Số Bidder nộp cọc mỗi phòng, phần còn lại là Spectator (mặc định: 30)")
    parser.add_argument("--storm", type=int, default=10,
                        help="Số Bidder đua bắn cùng 1 mức giá trong mỗi đợt (mặc định: 10)")
    parser.add_argument("--rounds", type=int, default=20,
                        help="Số đợt đua giá ở mỗi mức tải, tối đa 80 (mặc định: 20)")
    parser.add_argument("--drop-pct", type=float, default=15.0,
                        help="Tỉ lệ %% client ngắt cứng đột ngột ở pha cô lập lỗi (mặc định: 15, đặt 0 để bỏ qua)")
    parser.add_argument("--timeout", type=float, default=10.0,
                        help="Thời gian chờ tối đa (giây) cho mỗi lệnh hoặc gói broadcast (mặc định: 10)")
    parser.add_argument("--admin-user", default="admin", help="Tài khoản Admin (mặc định: admin)")
    parser.add_argument("--admin-pass", default="admin123", help="Mật khẩu Admin (mặc định: admin123)")
    args = parser.parse_args()

    if args.clients is not None and not (3 <= args.clients <= 950):
        parser.error("--clients phải nằm trong khoảng [3..950]")
    if args.rounds > 80:
        parser.error("--rounds phải <= 80 để giá không chạm trần 10x buy_price")

    return asyncio.run(async_main(args))


if __name__ == "__main__":
    raise SystemExit(main())
