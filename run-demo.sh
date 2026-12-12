#!/bin/sh
set -eu
cd "$(dirname "$0")"
bin=.
if [ ! -x ./aura_server ] || [ ! -x ./aura_client ]; then
 if [ -x linux-x86_64/aura_server ] && [ -x linux-x86_64/aura_client ]; then
  bin=linux-x86_64
 else
  make
 fi
fi
port=${AURA_PORT:-5050}
"$bin/aura_server" "$port" "${AURA_DB:-aura.db}" 127.0.0.1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true' EXIT
sleep 1
kill -0 "$pid" || exit 1
"$bin/aura_client" 127.0.0.1 "$port" &
a=$!
"$bin/aura_client" 127.0.0.1 "$port" &
b=$!
wait "$a" "$b"
