#!/usr/bin/env python3
"""End-to-end test for simplified 4-table / 2-tier auction system.

Requires binaries compiled with `make demo` (or `make asan`).
Run: python3 tests/test_e2e.py
"""

import os
import queue
import socket
import sqlite3
import subprocess
import sys
import threading
import time

DB_PATH = "data/e2e_test.db"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class ClientProc:
    def __init__(self, host: str, port: int, verbose: bool = True):
        cmd = ["./auction_client", host, str(port)]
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
        other = []
        while True:
            rem = max(0.05, deadline - time.monotonic())
            line = self.recv(timeout=rem)
            assert line != "PONG", "auction_client leaked PONG to stdout!"
            if line.startswith(prefix):
                return line
            if line.startswith("EVT\t"):
                self.pending_events.append(line)
            else:
                other.append(line)
            if time.monotonic() >= deadline:
                raise AssertionError(f"Timed out waiting for {prefix!r}; got {other} pending={self.pending_events}")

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

    def has_event(self, prefix: str, wait_sec: float = 0.4) -> bool:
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


def cleanup_db():
    for suffix in ("", "-wal", "-shm", "-journal"):
        p = DB_PATH + suffix
        if os.path.exists(p):
            os.remove(p)


def test_client_stdout_purity():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    port = srv.getsockname()[1]
    srv.listen(1)

    cli = ClientProc("127.0.0.1", port, verbose=True)
    conn, _ = srv.accept()
    conn.sendall(b"PONG\nOK\tHELLO\t1\n")
    assert cli.recv(timeout=3.0) == "OK\tHELLO\t1"
    assert cli.close() == 0
    assert any("[CLIENT]" in ln for ln in cli.stderr_lines)
    conn.close()

    cli2 = ClientProc("127.0.0.1", port, verbose=False)
    conn2, _ = srv.accept()
    conn2.close()
    assert cli2.proc.wait(timeout=5) == 2
    srv.close()
    print("[PASS] auction_client stdout purity + PONG swallow + exit codes (0, 2)")


def test_full_flow():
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
        admin = ClientProc("127.0.0.1", port)
        alice = ClientProc("127.0.0.1", port)
        bob = ClientProc("127.0.0.1", port)
        clients.extend([admin, alice, bob])

        # Auth + trailing arg checks + PROFILE/UPDATE/PASSWD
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

        # CREATE validation (min_tier only 0..1, integer checks)
        now_ms = int(time.time() * 1000)
        admin.send(f"CREATE\tBADT\tItem\t\tTot\tVN\t\t2\t{now_ms + 60000}\t1000000\t100000\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")
        admin.send(f"CREATE\tBADP\tItem\t\tTot\tVN\t\t0\t{now_ms - 1000}\t1000000\t100000\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")
        admin.send(f"CREATE\tBADS\tItem\t\tTot\tVN\t\t0\t{now_ms + 60000}\t1000000\t99999\t0\t25")
        assert admin.recv_expect("ERR\tCREATE\t400\t")

        # CREATE sid=1 (deposit rounding 1002*25/100=250.5 -> 251, end_ms=0 while ST_UPCOMING)
        admin.send(f"CREATE\tSP01\tWatch\tassets/w.jpg\tNew\tJP\tNo\t0\t{now_ms + 60000}\t1002\t200\t6000\t25")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t1"
        items, ok_list = admin.cmd_list("LIST", "ITEM\tLIST\t", "OK\tLIST\t")
        assert len(items) == 1 and ok_list == "OK\tLIST\t1"
        assert "\t0\t1002\t0\t251\t" in items[0], f"Expected end_ms=0 and dep=251 in {items[0]}"

        # Deposit, CANCEL, refund, and re-auction SP01 (keeps sid=1 intact)
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("OK\tDEPOSIT\t1\t251")
        alice.send("DEPOSIT\t1")
        assert alice.recv_expect("ERR\tDEPOSIT\t409\t")
        admin.send("CANCEL\t1")
        assert admin.recv_expect("OK\tCANCEL\t1")
        assert alice.recv_expect("EVT\tCANCELLED\t1")
        assert alice.recv_expect("EVT\tREFUND\t1\t251")

        # VIP tier check (min_tier=1)
        admin.send(f"CREATE\tVIP1\tRing\t\tNew\tFR\t\t1\t{now_ms + 60000}\t10000000\t1000000\t0\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t2"
        alice.send("DEPOSIT\t2")
        assert alice.recv_expect("ERR\tDEPOSIT\t403\t")

        # Re-auction SP01 as sid=3 (50M buynow to test VIP upgrade!) + sid=4 (open early for auto-switch room test)
        open_ms = int(time.time() * 1000) + 1200
        admin.send(f"CREATE\tSP01\tWatch VIP\t\tNew\tJP\t\t0\t{open_ms}\t10000000\t1000000\t50000000\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t3"
        # EVT REMIND goes ONLY to online ROLE_USER (alice & bob), NOT admin!
        assert alice.recv_expect("EVT\tREMIND\t3\t", timeout=3.0)
        assert bob.recv_expect("EVT\tREMIND\t3\t", timeout=3.0)
        assert not admin.has_event("EVT\tREMIND\t3\t", wait_sec=0.3), "Admin must NOT receive EVT REMIND!"

        alice.send("DEPOSIT\t3")
        assert alice.recv_expect("OK\tDEPOSIT\t3\t2000000")
        bob.send("DEPOSIT\t3")
        assert bob.recv_expect("OK\tDEPOSIT\t3\t2000000")

        # Session 4 for Spectator/Admin auto-switch vs Bidder 409
        admin.send(f"CREATE\tSP04\tCamera\t\tGood\tDE\t\t0\t{open_ms}\t1000000\t100000\t5000000\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t4"

        # Wait until sid=3 & sid=4 auto-open (no EVT OPENED in simplified spec)
        time.sleep(1.5)
        assert not alice.has_event("EVT\tOPENED\t", wait_sec=0.2)
        alice.send("DETAIL\t3")
        det3 = alice.recv_expect("OK\tDETAIL\t3\t")
        assert "\t1\t" in det3  # ST_ACTIVE

        # JOIN idempotent + Admin auto-switch + Bidder blocked 409
        admin.send("JOIN\t3")
        assert admin.recv_expect("OK\tJOIN\t3\tSPECTATOR\t")
        admin.send("JOIN\t4")
        assert admin.recv_expect("OK\tJOIN\t4\tSPECTATOR\t")  # auto-switch!
        admin.send("LEAVE\textra")
        assert admin.recv_expect("ERR\tLEAVE\t400\t")
        admin.send("LEAVE")
        assert admin.recv_expect("OK\tLEAVE\t4")

        alice.send("JOIN\t3")
        assert alice.recv_expect("OK\tJOIN\t3\tBIDDER\t10000000\t1000000\t50000000")
        assert alice.recv_expect("EVT\tROOM\t3\t0\t-\t")
        alice.send("JOIN\t3")
        assert alice.recv_expect("OK\tJOIN\t3\tBIDDER\t")  # idempotent
        alice.send("JOIN\t4")
        assert alice.recv_expect("ERR\tJOIN\t409\t")  # Bidder cannot switch without LEAVE

        bob.send("JOIN\t3")
        assert bob.recv_expect("OK\tJOIN\t3\tBIDDER\t")

        # BID, leader LEAVE/switch blocked (409), ERR 422 min price, OUTBID, leave+rejoin FEED sync, UNDO returns 400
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

        # Outbid alice can now LEAVE and rejoin with full synced EVT FEED history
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

        # BUYNOW + CONFIRM -> VIP upgrade (50M points!)
        alice.send("BUYNOW\t3")
        assert alice.recv_expect("OK\tBUYNOW\t3\t50000000")
        assert alice.recv_expect("EVT\tENDED\t3\t1\talice\t50000000")
        assert alice.recv_expect("EVT\tWIN\t3\t50000000\t2000000\t48000000\t")
        assert bob.recv_expect("EVT\tREFUND\t3\t2000000")

        alice.send("CONFIRM\t3")
        assert alice.recv_expect("OK\tCONFIRM\t3\t48000000\t50000000\t1")
        assert alice.recv_expect("EVT\tTIER\t1\t50000000")

        # LOG is Admin-only; HISTORY works for User
        alice.send("LOG\t3")
        assert alice.recv_expect("ERR\tLOG\t403\t")
        admin_logs, _ = admin.cmd_list("LOG\t3", "ITEM\tLOG\t", "OK\tLOG\t")
        assert any("\tTIER\t" in ln for ln in admin_logs)
        hist, ok_hist = alice.cmd_list("HISTORY", "ITEM\tHISTORY\t", "OK\tHISTORY\t")
        assert len(hist) == 2 and ok_hist == "OK\tHISTORY\t2"

        # 2x REJECT -> LOCK 24h (60s DEMO_MODE), NO point deduction!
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

        # Alice keeps 50M points & is now locked from DEPOSIT
        alice.send("PROFILE")
        prof = alice.recv_expect("OK\tPROFILE\t2\t")
        assert "\t50000000\t0\t" in prof, f"Expected unchanged 50M points and viol=0 in {prof}"
        admin.send(f"CREATE\tLOCK1\tLocked\t\tNew\tVN\t\t0\t{int(time.time() * 1000) + 60000}\t1000000\t100000\t0\t20")
        assert admin.recv_expect("OK\tCREATE\t") == "OK\tCREATE\t7"
        alice.send("DEPOSIT\t7")
        assert alice.recv_expect("ERR\tDEPOSIT\t403\t")

        # SQLite audit: 4 tables only (no items table)
        con = sqlite3.connect(DB_PATH)
        tables = {r[0] for r in con.execute("SELECT name FROM sqlite_master WHERE type='table'")}
        assert {"users", "sessions", "participants", "auction_logs"}.issubset(tables)
        assert "items" not in tables
        ev6 = {r[0] for r in con.execute("SELECT event_type FROM auction_logs WHERE session_id=6")}
        assert {"REJECT", "FORFEIT", "LOCK"}.issubset(ev6), ev6
        con.close()

        assert not any("newpass123" in ln or "secret123" in ln for ln in alice.stderr_lines)
        print("[PASS] full E2E flow (4 tables, 2 tiers, REMIND User-only, PROFILE/UPDATE/PASSWD, JOIN auto-switch, BUYNOW/VIP, 2x REJECT->LOCK no point deduct, Admin-only LOG)")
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
    test_client_stdout_purity()
    test_full_flow()
    print("=== ALL E2E CHECKS PASSED ===")
    return 0


if __name__ == "__main__":
    sys.exit(main())
