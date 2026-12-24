#define _POSIX_C_SOURCE 200809L
#include "common.h"
#include <sys/socket.h>
#include <openssl/evp.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/*
 * Hàm send_all()
 * Chức năng:
 *   Gửi đủ số byte đã yêu cầu trên một TCP socket; lặp nếu send() gửi thiếu.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 *   buffer: Con trỏ tới vùng nhớ chứa dữ liệu cần đọc/ghi.
 *   length: Số byte nội dung (không tự tính bằng sizeof của con trỏ).
 * Output:
 *   0 khi gửi thành công, -1 khi lỗi;
 */
int send_all(int socket_descriptor, const void *buffer, size_t length)
{
    const unsigned char *byte_cursor = buffer; // Con trỏ để theo dõi vị trí hiện tại trong bộ đệm dữ liệu
    while (length > 0)
    {
        // lưu số byte đã gửi tcong
        ssize_t bytes_processed = send(socket_descriptor,
                                       byte_cursor, // Gửi dữ liệu từ con trỏ byte_cursor, với số byte là length
                                       length,
                                       MSG_NOSIGNAL); // MSG_NOSIGNAL: tránh gửi tín hiệu SIGPIPE khi socket đã đóng
        if (bytes_processed < 0 && errno == EINTR)    // EINTR: lỗi do tín hiệu ngắt, lặp lại send()
            continue;
        if (bytes_processed <= 0)
            return -1;
        byte_cursor += bytes_processed;
        length -= (size_t)bytes_processed;
    }
    return 0;
}
/*
 * Hàm recv_all()
 * Chức năng:
 *   Nhận đủ số byte yêu cầu; lặp để khắc phục recv() nhận thiếu.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần nhận dữ liệu.
 *   buffer: Con trỏ tới vùng nhớ chứa dữ liệu cần đọc/ghi.
 *   length: Số byte nội dung (không tự tính bằng sizeof của con trỏ).
 * Output:
 *   0 khi nhận đủ, -1 khi lỗi/đóng
 */
int recv_all(int socket_descriptor, void *buffer, size_t length)
{
    unsigned char *byte_cursor = buffer;
    while (length > 0)
    {
        ssize_t bytes_processed = recv(socket_descriptor, byte_cursor, length, 0);
        // EINTR: lỗi do tín hiệu ngắt, lặp lại recv()
        if (bytes_processed < 0 && errno == EINTR)
            continue;
        if (bytes_processed <= 0)
            return -1;
        byte_cursor += bytes_processed;
        length -= (size_t)bytes_processed;
    }
    return 0;
}
/*
 * Hàm recv_line()
 * Chức năng:
 *   Đọc phần header văn bản cho đến ký tự xuống dòng; không đọc tràn sang payload.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 *   buffer: Con trỏ tới vùng nhớ chứa dữ liệu cần đọc/ghi.
 *   capacity: Dung lượng bộ đệm, tính bằng byte.
 * Output:
 *   0 khi đọc xong header; -1 khi lỗi, EOF hoặc quá dung lượng.
 */
int recv_line(int socket_descriptor, char *buffer, size_t capacity)
{
    if (capacity == 0)
        return -1;
    size_t byte_index = 0; // Chỉ số byte hiện tại trong bộ đệm, bắt đầu từ 0
    for (;;)
    {
        char next_character; // lưu ký tự nhận được từ client
        if (recv_all(socket_descriptor, &next_character, 1) != 0)
            return -1;
        if (next_character == '\n')
        {
            buffer[byte_index] = 0;
            return 0;
        }
        if (byte_index + 1 >= capacity) // ktra xem có đủ dung lượng để lưu ký tự tiếp theo và byte kết thúc không
            return -1;
        buffer[byte_index++] = next_character; // lưu
    }
}
/*
 * Hàm send_line()
 * Chức năng:
 *   Gửi chuỗi header và gửi thêm byte xuống dòng.
 * Input:
 *   socket_descriptor: File descriptor của kết nối TCP Socket cần gửi/nhận dữ liệu.
 *   line: Chuỗi lệnh người dùng nhập, đã loại bỏ xuống dòng.
 * Output:
 *   0 khi đã gửi header và xuống dòng; -1 nếu lỗi.
 */
int send_line(int socket_descriptor, const char *line)
{
    if (send_all(socket_descriptor, line, strlen(line)) != 0)
        return -1;

    if (send_all(socket_descriptor, "\n", 1) != 0)
        return -1;

    return 0;
}
/*
 * Hàm md5_hex()
 * Chức năng:
 *   Tính MD5 cho mảng byte và chuyển digest sang 32 ký tự HEX in hoa.
 * Input:
 *   data: Con trỏ tới dãy byte dữ liệu.
 *   length: Số byte nội dung (không tự tính bằng sizeof của con trỏ).
 *   output: Mảng đầu ra để lưu giá trị đã xử lý.
 * Output:
 *   0 khi băm thành công; -1 nếu OpenSSL không tính được digest.
 */
int md5_hex(const unsigned char *data, size_t length, char output[33])
{
    unsigned char digest[EVP_MAX_MD_SIZE]; // lưu trữ digest MD5, EVP_MAX_MD_SIZE là kích thước tối đa của digest
    unsigned int digest_length = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new(); // tạo đối tượng xử lý MD5
    if (!ctx ||
        EVP_DigestInit_ex(ctx, EVP_md5(), NULL) != 1 ||         // khởi tạo quá trình tính MD5
        EVP_DigestUpdate(ctx, data, length) != 1 ||             // Đưa dữ liệu cần tính MD5 vào quá trình xử lý
        EVP_DigestFinal_ex(ctx, digest, &digest_length) != 1 || // Lấy kết quả digest MD5 cuối cùng và lưu vào mảng digest, đồng thời lưu độ dài digest vào biến digest_length
        digest_length != 16)
    {
        EVP_MD_CTX_free(ctx);
        return -1;
    }
    EVP_MD_CTX_free(ctx); // giải phóng bộ nhớ của đối tượng xử lý MD5
    for (size_t byte_index = 0; byte_index < 16; byte_index++)
        sprintf(output + 2 * byte_index, "%02X", digest[byte_index]); // chuyển đổi từng byte của digest thành 2 ký tự HEX in hoa và lưu vào mảng output
    output[32] = 0;                                                   // Thêm ký tự kết thúc chuỗi vào cuối mảng output
    return 0;
}
/*
 * Hàm md5_file()
 * Chức năng:
 *   Tính MD5 của cả file bằng cách đọc nhiều khối, tránh nạp toàn bộ file vào RAM.
 * Input:
 *   path: Đường dẫn file do người dùng chọn hoặc nơi lưu file.
 *   output: Mảng đầu ra để lưu giá trị đã xử lý.
 * Output:
 *   0 khi băm xong file; -1 khi lỗi đọc/băm.
 */
int md5_file(const char *path, char output[33])
{
    FILE *file_stream = fopen(path, "rb");
    if (!file_stream)
        return -1;

    // data_bufer : lưu dữ liệu từ file
    unsigned char data_buffer[CHUNK], digest[EVP_MAX_MD_SIZE];
    unsigned int digest_length = 0;

    EVP_MD_CTX *ctx = EVP_MD_CTX_new(); // tạo đối tượng xử lý MD5
    if (!ctx ||
        EVP_DigestInit_ex(ctx, EVP_md5(), NULL) != 1) // khởi tạo quá trình tính MD5
    {
        EVP_MD_CTX_free(ctx);
        fclose(file_stream);
        return -1;
    }
    size_t got; // lưu số byte đọc được từ file
    while ((got = fread(data_buffer, 1, sizeof data_buffer, file_stream)) > 0)
        if (EVP_DigestUpdate(ctx, data_buffer, got) != 1) // Đưa dữ liệu cần tính MD5 vào quá trình xử lý
        {
            EVP_MD_CTX_free(ctx);
            fclose(file_stream);
            return -1;
        }
    int failed = ferror(file_stream) ||
                 EVP_DigestFinal_ex(ctx, digest, &digest_length) != 1 || // Lấy kết quả digest MD5 cuối cùng và lưu vào mảng digest, đồng thời lưu độ dài digest vào biến digest_length
                 digest_length != 16;
    EVP_MD_CTX_free(ctx);
    fclose(file_stream);
    if (failed)
        return -1;
    for (size_t byte_index = 0; byte_index < 16; byte_index++)
        sprintf(output + 2 * byte_index, "%02X", digest[byte_index]);
    output[32] = 0;
    return 0;
}
/*
 * Hàm split_md5()
 * Chức năng:
 *   Tách 32 ký tự MD5 thành chuỗi chữ cái A-F và chuỗi chữ số 0-9.
 * Input:
 *   md5: Chuỗi 32 ký tự HEX in hoa của digest MD5.
 *   letters: Mảng đầu ra chứa chỉ các chữ cái từ chuỗi MD5.
 *   digits: Mảng đầu ra chứa chỉ các chữ số từ chuỗi MD5.
 * Output:
 *   void; ghi hai chuỗi letters và digits có byte kết thúc.
 */
void split_md5(const char *md5, char *letters, char *digits)
{
    size_t l = 0, d = 0;
    for (size_t byte_index = 0; md5[byte_index]; byte_index++)
    {
        if (md5[byte_index] >= '0' && md5[byte_index] <= '9')
            digits[d++] = md5[byte_index];
        else
            letters[l++] = md5[byte_index];
    }
    letters[l] = 0;
    digits[d] = 0;
}
/*
 * Hàm valid_alnum()
 * Chức năng:
 *   Kiểm tra chuỗi không rỗng và chỉ gồm chữ cái ASCII hoặc chữ số.
 * Input:
 *   text: Chuỗi đầu vào C kết thúc bằng byte 0.
 * Output:
 *   1 nếu hợp lệ, 0 nếu sai.
 */
int valid_alnum(const char *text)
{
    // Kiểm tra chuỗi đầu vào
    if (*text == '\0')
        return 0;
    for (; *text; text++)
        if (!((*text >= '0' && *text <= '9') ||
              (*text >= 'a' && *text <= 'z') ||
              (*text >= 'A' && *text <= 'Z')))
            return 0;
    return 1;
}
/*
 * Hàm valid_port()
 * Chức năng:
 *   Kiểm tra và chuyển đổi PortNumber từ chuỗi ký tự sang int.
 * Input:
 *   text: Chuỗi đầu vào C kết thúc bằng byte 0.
 * Output:
 *   Số cổng kiểu int từ 1..65535, hoặc -1 khi chuỗi sai.
 */
int valid_port(const char *text)
{
    // Kiểm tra chuỗi đầu vào
    if (*text == '\0')
        return -1;
    char *parse_end; // Con trỏ trỏ tới ký tự tiếp theo sau số đã chuyển đổi
    errno = 0;
    long bytes_processed = strtol(text, &parse_end, 10); // strtol chuyển đổi chuỗi ký tự thành số nguyên dài (long) theo cơ số 10, parse_end trỏ tới ký tự tiếp theo sau số đã chuyển đổi
    if (errno || *parse_end != '\0' || bytes_processed < 1 || bytes_processed > 65535)
        return -1;
    return (int)bytes_processed;
}
