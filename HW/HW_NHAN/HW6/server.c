#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

/*
 * Hàm handle_string()
 * Chức năng:
 *   Server kiểm tra và xử lý chuỗi: băm MD5, tách Letters/Digits, trả phản hồi.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 *   length: Số byte nội dung (không tự tính bằng sizeof của con trỏ).
 *   client_label: Địa chỉ IP:Port của Client
 * Output:
 *   0 khi tiếp tục phục vụ, -1 nếu lỗi giao tiếp.
 */
static int handle_string(int socket_descriptor, size_t length, const char *client_label)
{
    if (length > 65536)
        return -1;
    char *text = malloc(length + 1);
    if (!text)
        return -1;
    if (recv_all(socket_descriptor, text, length) != 0)
    {
        free(text);
        return -1;
    }
    text[length] = 0;
    printf("[%s] Received string: \"%s\"\n", client_label, text);
    if (strlen(text) != length || valid_alnum(text) == 0)
    {
        puts("    -> Error: String contains non-alphanumeric characters. Error message sent.");
        fflush(stdout);
        free(text);
        return send_line(socket_descriptor, "Error: String contains non-alphanumeric characters");
    }
    char hash[33], letters[33], digits[33]; // hash : lưu trữ MD5 gồm 32 ký tự và ký tự kết thúc, letters : lưu trữ chữ cái, digits : lưu trữ chữ số
    if (md5_hex((unsigned char *)text, length, hash) != 0)
    {
        fprintf(stderr, "[%s] OpenSSL MD5 calculation failed.\n", client_label);
        free(text);
        return -1;
    }
    split_md5(hash, letters, digits);
    printf("    MD5          : %s\n    Letters      : %s\n    Digits       : %s\n", hash, letters, digits);
    fflush(stdout);
    free(text);
    // Gửi phản hồi cho Client: MD5, Letters, Digits
    if (send_line(socket_descriptor, letters) != 0 || send_line(socket_descriptor, digits) != 0)
        return -1;
    return 0;
}
/*
 * Hàm show_text()
 * Chức năng:
 *   Kiểm tra file có thể in như văn bản và hiển thị nội dung trên Server.
 * Input:
 *   path: Đường dẫn file do người dùng chọn hoặc nơi lưu file.
 *   size: Kích thước file hoặc số byte, tùy hàm.
 * Output:
 *   void, không có giá trị trả về; tác dụng là in nội dung nếu hợp lệ.
 */
static void show_text(const char *path, size_t size)
{
    if (size > 65536) // 64kb
        return;
    FILE *file_stream = fopen(path, "rb");
    if (!file_stream)
        return;
    unsigned char *data_buffer = malloc(size + 1); // luu trữ nội dung file + ký tự kết thúc
    if (!data_buffer)
    {
        fclose(file_stream);
        return;
    }
    int printable = 1;
    if (fread(data_buffer, 1, size, file_stream) != size)
        printable = 0;
    fclose(file_stream);
    for (size_t index = 0; printable && index < size; index++)
        if (data_buffer[index] == 0 ||
            (data_buffer[index] < 32 &&    // vì <32 là kí tự điều khiển
             data_buffer[index] != '\t' && // tab , newline và về đầu dòng
             data_buffer[index] != '\n' &&
             data_buffer[index] != '\r'))
            printable = 0;
    if (printable)
    {
        puts("    ----------------------- FILE CONTENT -----------------------");
        fwrite(data_buffer, 1, size, stdout);
        if (size && data_buffer[size - 1] != '\n')
            putchar('\n');
        puts("    ----------------------- END CONTENT ------------------------");
    }
    free(data_buffer);
}
/*
 * Hàm handle_file()
 * Chức năng:
 *   Server nhận byte file, lưu xuống đĩa, tính MD5 rồi trả cho Client.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 *   length: Số byte nội dung (không tự tính bằng sizeof của con trỏ).
 *   original_filename: Tham số kiểu const char *original_filename theo chữ ký hàm.
 *   addr: Địa chỉ IP/Port của Client
 *   port: Số cổng TCP hoặc phần cổng trong thông điệp.
 * Output:
 *   0 khi nhận và gửi MD5 thành công, -1 nếu lỗi.
 */
static int handle_file(int socket_descriptor, size_t length, const char *original_filename, const char *addr, unsigned port)
{
    // strchr kiểm tra xem chuỗi có chứa ký tự '/' hoặc '\' không, nếu có thì trả về -1 để tránh việc ghi file vào các thư mục có '/' hoặc '\'
    if (length >= MAX_FILE || !*original_filename || strchr(original_filename, '/') || strchr(original_filename, '\\'))
        return -1;
    // Tạo thư mục received_files nếu chưa tồn tại, 0755 là quyền truy cập
    // errno != EEXIST: kiểm tra xem lỗi có phải là thư mục đã tồn tại hay không, nếu không phải thì trả về -1
    if (mkdir("received_files", 0755) < 0 && errno != EEXIST)
        return -1;
    char path[700]; // lưu trữ đường dẫn file nhận được, 700 là kích thước đủ lớn để chứa đường dẫn
    snprintf(path, sizeof path, "received_files/%s_%u_%s", addr, port, original_filename);
    FILE *file_stream = fopen(path, "wb"); // wb : mở file để ghi nhị phân, nếu file không tồn tại thì tạo mới, nếu tồn tại thì ghi đè
    if (!file_stream)
        return -1;
    unsigned char data_buffer[CHUNK]; // lưu dữ liệu từ  client
    size_t left = length;
    while (left)
    {
        size_t byte_count = left < sizeof data_buffer ? left : sizeof data_buffer;
        if (recv_all(socket_descriptor, data_buffer, byte_count) != 0 ||
            // fwrite trả về số lượng phần tử đã ghi thành công, nếu không bằng byte_count thì có lỗi
            fwrite(data_buffer, 1, byte_count, file_stream) != byte_count)
        {
            fclose(file_stream);
            unlink(path); // unlink xóa file nếu có lỗi trong quá trình nhận dữ liệu hoặc ghi file
            return -1;
        }
        left -= byte_count;
    }
    if (fclose(file_stream) != 0) // đóng file, nếu lỗi thì xóa file và trả về -1
    {
        unlink(path);
        return -1;
    }
    char md5[33];
    if (md5_file(path, md5) != 0) // tính MD5 của file vừa nhận được, nếu lỗi thì trả về -1
    {
        fprintf(stderr, "OpenSSL MD5 calculation failed for file: %s\n", path);
        return -1;
    }
    printf("[%s:%u] Received file: \"%s\"\n", addr, port, original_filename);
    printf("    Saved at    : %s\n    File size   : %zu bytes\n", path, length);
    show_text(path, length);
    printf("    MD5         : %s\n", md5);
    fflush(stdout);
    return send_line(socket_descriptor, md5);
}
/*
 * Hàm serve_client()
 * Chức năng:
 *   Vòng phục vụ một Client: đọc header/frame, phân nhánh loại lệnh, giữ kết nối.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu
 *   client_label: Tham số kiểu struct sockaddr_in client_label
 * Output:
 *   void; xử lý cho tới khi Client đóng kết nối/lỗi.
 */
static void serve_client(int socket_descriptor, struct sockaddr_in client_label)
{
    char ip[INET_ADDRSTRLEN];                                  // Lưu trữ địa chỉ IP dạng chuỗi
    inet_ntop(AF_INET, &client_label.sin_addr, ip, sizeof ip); // Chuyển đổi địa chỉ IP từ dạng nhị phân sang chuỗi
    unsigned port = ntohs(client_label.sin_port);              // Chuyển đổi số cổng từ network byte order sang host byte order
    printf("[%s:%u] Client connected.\n", ip, port);
    fflush(stdout);
    char line[1024], address[128];                        // line lưu lệnh từ client , address lưu địa chỉ IP:Port của client
    snprintf(address, sizeof address, "%s:%u", ip, port); // Tạo chuỗi địa chỉ IP:Port của client
    while (recv_line(socket_descriptor, line, sizeof line) == 0)
    {
        char *parse_end; // Con trỏ để xác định vị trí kết thúc của phần số trong chuỗi lệnh
        errno = 0;       // Reset errno trước khi gọi strtoul hoặc strtoull để kiểm tra lỗi
        if (strncmp(line, "STR ", 4) == 0)
        {
            // byte_count là số byte cần nhận từ client, strtoul chuyển đổi chuỗi thành unsigned long , bỏ qua STR_ , parse_end trỏ tới ký tự tiếp theo sau số byte, Số 10 là cơ số (base) mà strtoul() sử dụng để chuyển chuỗi thành số nguyên
            unsigned long byte_count = strtoul(line + 4, &parse_end, 10);
            if (errno ||              // Kiểm tra lỗi chuyển đổi chuỗi sang số
                *parse_end != '\0' || // Kiểm tra xem có ký tự nào sau số byte không
                byte_count > 65536 || // Kiểm tra xem số byte có vượt quá giới hạn 65536 không
                handle_string(socket_descriptor, (size_t)byte_count, address) != 0)
                break;
        }
        else if (strncmp(line, "FILE ", 5) == 0) // vd : FILE 1234 example.txt
        {
            unsigned long long byte_count = strtoull(line + 5, &parse_end, 10);
            if (errno ||
                *parse_end != ' ' ||
                byte_count >= MAX_FILE)
                break;
            char *original_filename = parse_end + 1; // đang ở space -> lấy tên file
            if (handle_file(socket_descriptor, (size_t)byte_count, original_filename, ip, port) != 0)
                break;
        }
        else if (strncmp(line, "EXIT", 4) == 0)
            break;
        else if (send_line(socket_descriptor, "Error: Invalid command") != 0)
            break;
    }
    printf("[%s:%u] Client disconnected.\n", ip, port);
    fflush(stdout);
    close(socket_descriptor);
}
/*
 * Hàm main()
 * Chức năng:
 *   Điểm bắt đầu chương trình: kiểm tra tham số, khởi tạo Socket và điều phối luồng xử lý chính.
 * Input:
 *   argc: Số đối số dòng lệnh, tính cả tên chương trình.
 *   argv: Mảng các chuỗi đối số từ Terminal; argv[0] là tên chương trình.
 * Output:
 *   0 khi Client thoát bình thường; 1 khi lỗi; Server dùng vòng accept() chạy liên tục.
 */
int main(int argc, char **argv)
{

    // ./server 5050

    if (argc != 2 || valid_port(argv[1]) < 0)
    {
        fprintf(stderr, "Usage: %s PortNumber\n", argv[0]);
        return 1;
    }
    // SIGPIPE : tín hiệu gửi đến ctr, khi ctr cố write hoặc send vào socket đã đóng
    // SIG_IGN: Yêu cầu hệ điều hành bỏ qua tín hiệu

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {0};  // Cấu trúc sigaction để thiết lập hành vi xử lý tín hiệu
    sa.sa_handler = SIG_IGN;    // Thiết lập hành động khi nhận signal là bỏ qua signal
    sa.sa_flags = SA_NOCLDWAIT; // SA_NOCLDWAIT: Yêu cầu hệ điều hành không giữ trạng thái kết thúc của tiến trình con
    sigaction(SIGCHLD, &sa, NULL);

    // Tạo socket TCP
    int socket_descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_descriptor < 0)
    {
        perror("socket");
        return 1;
    }

    int opt = 1;
    // Cho phép tái sử dụng địa chỉ và cổng khi socket được đóng, tránh lỗi "Address already in use" khi khởi động lại server nhanh chóng
    setsockopt(socket_descriptor,
               SOL_SOCKET,   // Cấp độ socket
               SO_REUSEADDR, // Tùy chọn để tái sử dụng địa chỉ
               &opt,         // bật  tùy chọn
               sizeof opt);

    // Cấu hình địa chỉ và cổng cho socket
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;                            // ipv4
    address.sin_addr.s_addr = htonl(INADDR_ANY);             // Chấp nhận kết nối từ bất kỳ địa chỉ IP nào
    address.sin_port = htons((uint16_t)valid_port(argv[1])); // Chuyển đổi PortNumber sang network byte order
    if (bind(socket_descriptor,
             (struct sockaddr *)&address,
             sizeof address) < 0 ||
        listen(socket_descriptor, 16) < 0)
    {
        perror("bind/listen");
        close(socket_descriptor);
        return 1;
    }
    printf("TCP server started at port %s. Waiting for clients...\n", argv[1]);
    fflush(stdout);
    for (;;)
    {
        struct sockaddr_in client_label;
        socklen_t payload_length = sizeof client_label;
        // Chấp nhận kết nối từ client, trả về file descriptor mới cho kết nối này
        int client_connection = accept(socket_descriptor,
                                       (struct sockaddr *)&client_label,
                                       &payload_length);
        if (client_connection < 0)
        {
            if (errno != EINTR)
                perror("accept");
            continue;
        }
        pid_t pid = fork(); // Tạo tiến trình con để phục vụ client
        if (pid < 0)
        {
            perror("fork");
            close(client_connection); // Đóng kết nối nếu fork thất bại
            continue;
        }
        if (pid == 0)
        {
            close(socket_descriptor);                      // đóng vì tién trình con chỉ xử lí client , khong cần gneh kết nối mới
            serve_client(client_connection, client_label); // Phục vụ client trong tiến trình con
            _exit(0);
        }
        close(client_connection);
    }
}
