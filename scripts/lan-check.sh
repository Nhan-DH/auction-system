#!/usr/bin/env bash
# Ho tro thiet lap ket noi mang LAN nhieu client & kiem chung Wireshark (Nhom 11)
# Tac gia: Trinh Duc Trung (20235854)
#
# Su dung:
#   ./scripts/lan-check.sh server [port]
#   ./scripts/lan-check.sh client <server_lan_ip> [port]

set -euo pipefail

MODE="${1:-help}"
OS="$(uname -s)"

show_lan_ips() {
    if [[ "$OS" == "Darwin" ]]; then
        for iface in en0 en1 en2; do
            ip="$(ipconfig getifaddr "$iface" 2>/dev/null || true)"
            if [[ -n "$ip" ]]; then
                echo "  - ${iface}: ${ip}"
            fi
        done
    else
        ip -4 -o addr show scope global 2>/dev/null | awk '{print "  - " $2 ": " $4}' || hostname -I
    fi
}

case "$MODE" in
    server)
        PORT="${2:-5500}"
        echo "=== Thiet lap Server LAN (port ${PORT}) ==="
        echo "1. Dia chi IPv4 LAN cua may nay:"
        show_lan_ips
        echo "2. Mo firewall cong TCP ${PORT}:"
        if [[ "$OS" == "Darwin" ]]; then
            echo "   System Settings -> Network -> Firewall -> Options -> cho phep ./auction_server"
        else
            echo "   sudo ufw allow ${PORT}/tcp"
        fi
        echo "3. Chay server che do demo + log chi tiet:"
        echo "   make demo && ./auction_server ${PORT} -v"
        echo "4. Bo 4 filter Wireshark (chon dung card LAN, KHONG chon loopback):"
        echo "   - tcp.port == ${PORT}"
        echo "   - tcp.port == ${PORT} && tcp.len > 0"
        echo "   - ip.addr == <CLIENT_LAN_IP> && tcp.port == ${PORT}"
        echo "   - tcp.port == ${PORT} && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)"
        echo "5. Doi chieu 3 nguon sau khi test:"
        echo "   - Wireshark: Follow -> TCP Stream"
        echo "   - Log: logs/server_*.log va logs/client_*_pid*.log"
        echo "   - SQLite: sqlite3 data/auction.db \"SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;\""
        ;;
    client)
        HOST="${2:-}"
        PORT="${3:-5500}"
        if [[ -z "$HOST" ]]; then
            echo "Usage: $0 client <server_lan_ip> [port]" >&2
            exit 1
        fi
        echo "=== Kiem tra ket noi LAN toi ${HOST}:${PORT} ==="
        echo "[1/2] ping -c 3 ${HOST}"
        ping -c 3 "$HOST" || echo "  (Canh bao: ICMP co the bi chan boi firewall; tiep tuc kiem tra TCP)"
        echo "[2/2] TCP probe: nc -vz -w 3 ${HOST} ${PORT}"
        nc -vz -w 3 "$HOST" "$PORT"
        echo "OK! Chay client:"
        echo "   ./auction_client ${HOST} ${PORT} -v"
        ;;
    *)
        echo "Usage:"
        echo "  $0 server [port]                   # In IP LAN, firewall & 4 filter Wireshark"
        echo "  $0 client <server_lan_ip> [port]   # Kiem tra ping + TCP probe toi server"
        exit 1
        ;;
esac
