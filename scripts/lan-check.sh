#!/usr/bin/env bash
## @file lan-check.sh
## @author Trịnh Đức Trung (20235854)
## @brief Script hỗ trợ thiết lập kết nối mạng LAN nhiều client và kiểm chứng gói tin Wireshark.
## @details
## Cung cấp hai chế độ dòng lệnh chính:
## - `server [port]`: in danh sách địa chỉ IPv4 LAN, hướng dẫn mở firewall TCP, lệnh chạy
##   server demo có log chi tiết và bộ 4 bộ lọc Wireshark cùng cách đối chiếu 3 nguồn log.
## - `client <server_lan_ip> [port]`: kiểm tra thông mạch mạng tới máy server bằng `ping`
##   (ICMP) và `nc -vz` (bắt tay TCP).

set -euo pipefail

# Đọc chế độ chạy từ tham số đầu tiên (mặc định: help) và xác định hệ điều hành hiện tại.
MODE="${1:-help}"
OS="$(uname -s)"

## @brief Liệt kê các địa chỉ IPv4 LAN của máy hiện tại.
## @details
## Trên macOS (`Darwin`), lần lượt truy vấn các interface phổ biến `en0`, `en1`, `en2`
## bằng `ipconfig getifaddr`. Trên Linux, sử dụng `ip -4 -o addr show scope global`
## (dự phòng `hostname -I` nếu lệnh `ip` không khả dụng).
show_lan_ips() {
    if [[ "$OS" == "Darwin" ]]; then
        # macOS: quét qua 3 cổng mạng phổ biến (Wi-Fi/Ethernet) và bỏ qua cổng không có IP.
        for iface in en0 en1 en2; do
            ip="$(ipconfig getifaddr "$iface" 2>/dev/null || true)"
            if [[ -n "$ip" ]]; then
                echo "  - ${iface}: ${ip}"
            fi
        done
    else
        # Linux: lấy mọi IPv4 phạm vi global; dự phòng hostname -I nếu thiếu công cụ ip.
        ip -4 -o addr show scope global 2>/dev/null | awk '{print "  - " $2 ": " $4}' || hostname -I
    fi
}

case "$MODE" in
    ## @brief Chế độ máy chủ: hướng dẫn mở cổng, chạy server demo và cấu hình bộ lọc Wireshark.
    server)
        # Cổng mặc định 5500 nếu người dùng không truyền tham số thứ hai.
        PORT="${2:-5500}"
        echo "=== Thiet lap Server LAN (port ${PORT}) ==="
        echo "1. Dia chi IPv4 LAN cua may nay:"
        show_lan_ips
        # In hướng dẫn mở tường lửa tương ứng theo hệ điều hành macOS hoặc Linux.
        echo "2. Mo firewall cong TCP ${PORT}:"
        if [[ "$OS" == "Darwin" ]]; then
            echo "   System Settings -> Network -> Firewall -> Options -> cho phep ./auction_server"
        else
            echo "   sudo ufw allow ${PORT}/tcp"
        fi
        # In lệnh biên dịch/khởi chạy demo kèm log chi tiết (-v).
        echo "3. Chay server che do demo + log chi tiet:"
        echo "   make demo && ./auction_server ${PORT} -v"
        # In 4 bộ lọc Wireshark cơ bản (chọn đúng card LAN thay vì loopback).
        echo "4. Bo 4 filter Wireshark (chon dung card LAN, KHONG chon loopback):"
        echo "   - tcp.port == ${PORT}"
        echo "   - tcp.port == ${PORT} && tcp.len > 0"
        echo "   - ip.addr == <CLIENT_LAN_IP> && tcp.port == ${PORT}"
        echo "   - tcp.port == ${PORT} && (tcp.flags.syn == 1 || tcp.flags.fin == 1 || tcp.flags.reset == 1)"
        # Hướng dẫn đối chiếu 3 nguồn log sau khi chạy kiểm thử thực tế.
        echo "5. Doi chieu 3 nguon sau khi test:"
        echo "   - Wireshark: Follow -> TCP Stream"
        echo "   - Log: logs/server_*.log va logs/client_*_pid*.log"
        echo "   - SQLite: sqlite3 data/auction.db \"SELECT id, session_id, event_type, username, detail FROM auction_logs ORDER BY id;\""
        ;;
    ## @brief Chế độ máy khách: kiểm tra kết nối ICMP và cổng TCP tới server LAN.
    client)
        HOST="${2:-}"
        PORT="${3:-5500}"
        # Bắt buộc phải cung cấp địa chỉ IP LAN của máy server.
        if [[ -z "$HOST" ]]; then
            echo "Usage: $0 client <server_lan_ip> [port]" >&2
            exit 1
        fi
        echo "=== Kiem tra ket noi LAN toi ${HOST}:${PORT} ==="
        # Bước 1: Thử ICMP ping (chỉ cảnh báo nếu firewall chặn ping vì TCP vẫn có thể mở).
        echo "[1/2] ping -c 3 ${HOST}"
        ping -c 3 "$HOST" || echo "  (Canh bao: ICMP co the bi chan boi firewall; tiep tuc kiem tra TCP)"
        # Bước 2: Thử bắt tay TCP trực tiếp tới cổng server với timeout 3 giây.
        echo "[2/2] TCP probe: nc -vz -w 3 ${HOST} ${PORT}"
        nc -vz -w 3 "$HOST" "$PORT"
        echo "OK! Chay client:"
        echo "   ./auction_client ${HOST} ${PORT} -v"
        ;;
    *)
        # Nhánh mặc định: hiển thị hướng dẫn sử dụng khi truyền sai hoặc thiếu chế độ.
        echo "Usage:"
        echo "  $0 server [port]                   # In IP LAN, firewall & 4 filter Wireshark"
        echo "  $0 client <server_lan_ip> [port]   # Kiem tra ping + TCP probe toi server"
        exit 1
        ;;
esac
