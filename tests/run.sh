#!/bin/sh
set -eu
dir=$(mktemp -d)
port=${AURA_TEST_PORT:-15521}
./aura_server "$port" "$dir/gui.db" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; rm -f "$dir/gui.db" "$dir/gui.db-wal" "$dir/gui.db-shm"; rmdir "$dir"' EXIT
sleep 1
kill -0 "$pid"
./"$1" "$port"
