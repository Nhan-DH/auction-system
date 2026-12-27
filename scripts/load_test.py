#!/usr/bin/env python3
"""Probe concurrent TCP client capacity.

Example: python3 scripts/load_test.py 127.0.0.1 5500 --max-clients 1000
"""

import argparse
import asyncio
import math
import time
from typing import NamedTuple


class Result(NamedTuple):
    peak_healthy: int
    failed_probe: int | None
    lost_clients: int
    failure_reason: str | None
    elapsed: float


async def _heartbeat(
    reader: asyncio.StreamReader,
    writer: asyncio.StreamWriter,
    interval: float,
    timeout: float,
    state: dict[str, str | None],
) -> None:
    try:
        while True:
            await asyncio.sleep(interval)
            writer.write(b"PING\n")
            await asyncio.wait_for(writer.drain(), timeout)
            response = await asyncio.wait_for(reader.readline(), timeout)
            if response != b"PONG\n":
                raise ConnectionError("heartbeat did not receive PONG")
    except asyncio.CancelledError:
        raise
    except (ConnectionError, OSError, asyncio.TimeoutError) as exc:
        state["error"] = str(exc) or type(exc).__name__
    finally:
        writer.close()
        try:
            await writer.wait_closed()
        except (ConnectionError, OSError):
            pass


async def run_load_test(
    host: str,
    port: int,
    max_clients: int,
    ramp_delay: float,
    duration: float,
    ping_interval: float,
    timeout: float,
) -> Result:
    clients: list[tuple[asyncio.StreamWriter, asyncio.Task[None], dict[str, str | None]]] = []
    peak_healthy = 0
    failed_probe = None
    failure_reason = None
    started = time.monotonic()

    try:
        for attempt in range(1, max_clients + 1):
            if any(state["error"] for _, _, state in clients):
                break

            writer = None
            try:
                reader, writer = await asyncio.wait_for(
                    asyncio.open_connection(host, port), timeout
                )
                writer.write(b"PING\n")
                await asyncio.wait_for(writer.drain(), timeout)
                response = await asyncio.wait_for(reader.readline(), timeout)
                if response != b"PONG\n":
                    message = response.decode("utf-8", errors="replace").strip()
                    raise ConnectionError(message or "connection closed before PONG")
            except (ConnectionError, OSError, asyncio.TimeoutError) as exc:
                failed_probe = attempt
                failure_reason = str(exc) or type(exc).__name__
                if writer is not None:
                    writer.close()
                    try:
                        await writer.wait_closed()
                    except (ConnectionError, OSError):
                        pass
                break

            state: dict[str, str | None] = {"error": None}
            task = asyncio.create_task(
                _heartbeat(reader, writer, ping_interval, timeout, state)
            )
            clients.append((writer, task, state))
            peak_healthy = max(
                peak_healthy, sum(not client[2]["error"] for client in clients)
            )
            if ramp_delay:
                await asyncio.sleep(ramp_delay)

        await asyncio.sleep(duration)
        lost_clients = sum(bool(state["error"]) for _, _, state in clients)
        return Result(
            peak_healthy,
            failed_probe,
            lost_clients,
            failure_reason,
            time.monotonic() - started,
        )
    finally:
        tasks = []
        for writer, task, _ in clients:
            writer.close()
            task.cancel()
            tasks.append(task)
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)


def _positive_int(value: str) -> int:
    parsed = int(value)
    if parsed < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return parsed


def _positive_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed) or parsed <= 0:
        raise argparse.ArgumentTypeError("must be greater than 0")
    return parsed


def _nonnegative_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed) or parsed < 0:
        raise argparse.ArgumentTypeError("must not be negative")
    return parsed


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Ramp up TCP clients, keep them alive with PING, and report capacity.",
        epilog="Example: python3 scripts/load_test.py 127.0.0.1 5500 --max-clients 1000",
    )
    parser.add_argument("host", help="server hostname or IPv4 address")
    parser.add_argument("port", type=int, help="server TCP port")
    parser.add_argument("--max-clients", type=_positive_int, default=1000)
    parser.add_argument("--ramp-delay", type=_nonnegative_float, default=0.02,
                        help="seconds between client connections (default: 0.02)")
    parser.add_argument("--duration", type=_positive_float, default=30,
                        help="seconds to hold connections after ramp-up (default: 30)")
    parser.add_argument("--ping-interval", type=_positive_float, default=10,
                        help="seconds between heartbeats; must be below server idle timeout")
    parser.add_argument("--timeout", type=_positive_float, default=5,
                        help="connect/response timeout in seconds (default: 5)")
    args = parser.parse_args()

    if not 1 <= args.port <= 65535:
        parser.error("port must be between 1 and 65535")
    if args.ping_interval >= 30:
        parser.error("ping-interval must be below the server's 30-second idle timeout")

    try:
        result = asyncio.run(
            run_load_test(
                args.host,
                args.port,
                args.max_clients,
                args.ramp_delay,
                args.duration,
                args.ping_interval,
                args.timeout,
            )
        )
    except (OSError, asyncio.TimeoutError) as exc:
        parser.exit(2, f"Could not run load test: {exc}\n")

    print(f"Peak responsive clients: {result.peak_healthy}")
    if result.failed_probe is None and result.lost_clients == 0:
        print(
            f"All {result.peak_healthy} tested clients stayed responsive; "
            "capacity is at least this high."
        )
    elif result.failed_probe is not None:
        print(
            f"First unsuccessful client: {result.failed_probe} "
            f"({result.failure_reason or 'an existing client stopped responding'})."
        )
    else:
        print("An existing client stopped responding during ramp-up; capacity is inconclusive.")
    print(f"Clients lost during test: {result.lost_clients}")
    print(f"Elapsed: {result.elapsed:.1f}s")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
