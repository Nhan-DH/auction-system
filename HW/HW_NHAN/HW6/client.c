#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <arpa/inet.h>  // inet_pton, htons
#include <errno.h>      // errno
#include <stdio.h>      // printf, fprintf, perror, fgets
#include <stdlib.h>     // malloc, free
#include <string.h>     // strlen, strcmp, strncmp, strrchr, strcspn
#include <sys/socket.h> // socket, connect, send, recv
#include <sys/stat.h>   // stat, S_ISREG
#include <unistd.h>     // close, read, write

/*
 * Hàm input_line()
 * Chức năng:
 *   Đọc một dòng stdin vào mảng rồi loại bỏ xuống dòng.
 * Input:
 *   data_buffer: Con trỏ/mảng lưu byte dữ liệu đầu vào hoặc đầu ra.
 *   buffer_capacity: Dung lượng vùng đệm theo byte.
 * Output:
 *   0 khi đọc được dòng, -1 khi EOF/lỗi.
 */
static int input_line(char *data_buffer, size_t buffer_capacity)
{
    if (!fgets(data_buffer, (int)buffer_capacity, stdin))
        return -1;
    data_buffer[strcspn(data_buffer, "\r\n")] = 0;
    return 0;
}
/*
 * Hàm send_string_mode()
 * Chức năng:
 *   Xử lý menu gửi chuỗi: giao thức STR, nhận hai phần MD5 rồi đối chiếu.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 * Output:
 *   0: quay lại MENU; -1: lỗi giao tiếp cần dừng Client.
 */
static int send_string_mode(int socket_descriptor)
{
    // text: chuỗi người dùng nhập, header: chuỗi lệnh gửi đi
    // letters/digits: nhận từ Server
    // hash: MD5 tính từ Client  ,local_letters/local_digits: tính từ Client
    char text[65537], header[80], letters[64], digits[64], hash[33], local_letters[33], local_digits[33];
    while (1)
    {
        printf("Enter string: ");
        fflush(stdout);
        if (input_line(text, sizeof text) != 0 || text[0] == '\0')
            return 0;
        snprintf(header, sizeof header, "STR %zu", strlen(text));
        if (send_line(socket_descriptor, header) != 0 || send_all(socket_descriptor, text, strlen(text)) != 0)
            return -1;
        if (recv_line(socket_descriptor, letters, sizeof letters) != 0)
            return -1;
        if (!strncmp(letters, "Error", 5) || !strncmp(letters, "Invalid", 7))
        {
            puts(letters);
            continue;
        }
        if (recv_line(socket_descriptor, digits, sizeof digits) != 0)
            return -1;
        printf("Letters: %s\nDigits : %s\n", letters, digits);
        // Tính MD5 từ Client để đối chiếu với Server
        if (md5_hex((unsigned char *)text, strlen(text), hash) != 0)
        {
            fprintf(stderr, "OpenSSL MD5 calculation failed.\n");
            return -1;
        }
        split_md5(hash, local_letters, local_digits);
        printf("Check  : %s\n", (!strcmp(letters, local_letters) && !strcmp(digits, local_digits)) ? "Match" : "Mismatch");
    }
}
/*
 * Hàm send_file_mode()
 * Chức năng:
 *   Đọc và gửi file qua mạng, nhận mã băm Server để so sánh.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 * Output:
 *   0: quay lại MENU; -1: lỗi giao tiếp cần kết thúc Client.
 */
static int send_file_mode(int socket_descriptor)
{
    // path: đường dẫn file, header: chuỗi lệnh gửi đi, received_md5: MD5 nhận từ Server, local_md5: MD5 tính từ Client
    char path[1024], header[1600], received_md5[128], local_md5[33];
    printf("Enter file path: ");
    fflush(stdout);
    if (input_line(path, sizeof path) != 0 || path[0] == '\0')
        return 0;
    // cấu trúc stat để lấy thông tin file, kiểm tra file tồn tại, là file thường, kích thước < 10MB
    struct stat file_information;
    if (stat(path, &file_information) < 0) // stat() nhận vào đường dẫn file và điền thông tin vào file_information
    {
        printf("Error: File '%s' not found.\n", path);
        return 0;
    }
    if (!S_ISREG(file_information.st_mode)) // Kiểm tra xem file có phải là file thường không
    {
        printf("Error: '%s' is not a regular file.\n", path);
        return 0;
    }
    // Kiểm tra kích thước file, nếu < 0 hoặc >= 10MB thì báo lỗi
    if (file_information.st_size < 0 || (uint64_t)file_information.st_size >= MAX_FILE)
    {
        puts("Error: File size must be less than 10MB.");
        return 0;
    }
    // Mở file để đọc nội dung, nếu không mở được thì báo lỗi , rb là chế độ đọc nhị phân
    FILE *file_stream = fopen(path, "rb");
    if (!file_stream)
    {
        perror("fopen");
        return 0;
    }
    const char *name = strrchr(path, '/'); // Tìm ký tự '/' cuối cùng trong đường dẫn để lấy tên file
    if (name != NULL)
        name = name + 1; // Nếu tìm thấy, trỏ đến ký tự tiếp theo (tên file)
    else
        name = path; // Nếu không tìm thấy, tên file là toàn bộ đường dẫn

    if (name[0] == '\0' || strlen(name) > 255 || strchr(name, '\\')) // strchr để tìm kí tự \\ trong tên file
    {
        fclose(file_stream);
        puts("Error: Invalid file name");
        return 0;
    }
    // Tính MD5 của file
    if (md5_file(path, local_md5) != 0)
    {
        fclose(file_stream);
        fprintf(stderr, "OpenSSL MD5 calculation failed for file: %s\n", path);
        return 0;
    }
    snprintf(header, sizeof header, "FILE %llu %s", (unsigned long long)file_information.st_size, name);
    if (send_line(socket_descriptor, header) != 0)
    {
        fclose(file_stream);
        return -1;
    }
    unsigned char data_buffer[CHUNK];                          // lưu khối dữ liệu để đọc và gửi, CHUNK = 8192 byte
    size_t bytes_remaining = (size_t)file_information.st_size; // số byte còn lại cần gửi
    while (bytes_remaining)
    {

        size_t bytes_needed = bytes_remaining < sizeof(data_buffer) ? bytes_remaining : sizeof(data_buffer);
        size_t bytes_read = fread(data_buffer,  // buffer để lưu dữ liệu đọc từ file
                                  1,            // kích thước mỗi phần tử là 1 byte
                                  bytes_needed, // số phần tử cần đọc, tối đa là bytes_needed
                                  file_stream); // đọc từ file_stream vào data_buffer, trả về số byte thực sự đọc được
        if (bytes_read != bytes_needed || send_all(socket_descriptor, data_buffer, bytes_read) != 0)
        {
            fclose(file_stream);
            return -1;
        }
        bytes_remaining -= bytes_read;
    }
    fclose(file_stream);
    // Nhận MD5 từ Server để so sánh với MD5 tính từ Client
    if (recv_line(socket_descriptor, received_md5, sizeof(received_md5)) != 0)
        return -1;
    printf("Sent %llu bytes of file '%s' to server.\nMD5: %s\nCheck: %s\n",
           (unsigned long long)file_information.st_size, name, received_md5, !strcmp(received_md5, local_md5) ? "Match" : "Mismatch");
    return 0;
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
    // ./client 127.0.0.1 5500
    if (argc != 3 || valid_port(argv[2]) < 0)
    {
        fprintf(stderr, "Usage: %s IP Port(1 đến 65535)\n", argv[0]);
        return 1;
    }
    // khởi tạo server_address với các trường bằng 0
    struct sockaddr_in server_address = {0};
    server_address.sin_family = AF_INET;                            // IPv4
    server_address.sin_port = htons((uint16_t)valid_port(argv[2])); // chuyển đổi PortNumber sang network byte order
    if (inet_pton(AF_INET, argv[1], &server_address.sin_addr) != 1) // chuyển đổi địa chỉ IP từ chuỗi sang nhị phân, kiểm tra hợp lệ
    {
        fprintf(stderr, "Invalid IP\n");
        return 1;
    }

    // tạo socket tcp
    int socket_descriptor = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_descriptor < 0 || connect(socket_descriptor,
                                         (struct sockaddr *)&server_address,
                                         sizeof server_address) < 0)
    {
        perror("connect");
        return 1;
    }
    char menu_choice[128];
    int result = 0; // lưu giá trị trả về của main, 0: bình thường, 1: lỗi
    for (;;)
    {
        printf("\nMENU\n-----------------------------------\n1. Send any string\n2. Send file content\n3. Exit\nYour choice: ");
        fflush(stdout);
        if (input_line(menu_choice, sizeof menu_choice) != 0 || !strcmp(menu_choice, "3"))
            break;
        int result_code = 0;
        if (!strcmp(menu_choice, "1"))
            result_code = send_string_mode(socket_descriptor);
        else if (!strcmp(menu_choice, "2"))
            result_code = send_file_mode(socket_descriptor);
        else
        {
            puts("Error: Invalid menu choice");
            continue;
        }
        if (result_code != 0)
        {
            result = 1;
            break;
        }
    }
    close(socket_descriptor);
    puts("Connection closed. Goodbye!");
    return result;
}
