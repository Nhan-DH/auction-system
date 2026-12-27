import asyncio
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from load_test import run_load_test


class LoadTestTests(unittest.IsolatedAsyncioTestCase):
    async def test_reports_live_capacity_and_keeps_clients_alive(self):
        active = set()
        limit = 2

        async def handle(reader, writer):
            active.add(writer)
            try:
                if len(active) > limit:
                    writer.write(b"ERR\tCONNECT\t503\tServer da day\n")
                    await writer.drain()
                    return
                while line := await reader.readline():
                    if line == b"PING\n":
                        writer.write(b"PONG\n")
                        await writer.drain()
            finally:
                active.discard(writer)
                writer.close()
                await writer.wait_closed()

        server = await asyncio.start_server(handle, "127.0.0.1", 0)
        try:
            port = server.sockets[0].getsockname()[1]
            result = await run_load_test(
                "127.0.0.1", port, 4, 0.01, 0.15, 0.02, 0.2
            )
            self.assertEqual(result.peak_healthy, limit)
            self.assertEqual(result.failed_probe, limit + 1)
            self.assertEqual(result.lost_clients, 0)
        finally:
            server.close()
            await server.wait_closed()


if __name__ == "__main__":
    unittest.main()
