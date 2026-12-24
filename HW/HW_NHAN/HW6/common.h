#ifndef COMMON_H
#define COMMON_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#define MAX_FILE (10u * 1024u * 1024u)
#define CHUNK 8192
/* Send/recv exactly n bytes on TCP. */
int send_all(int socket_descriptor, const void *buffer, size_t length);
int recv_all(int socket_descriptor, void *buffer, size_t length);
/* Receive line without trailing newline, consuming exactly header bytes. */
int recv_line(int socket_descriptor, char *buffer, size_t capacity);
int send_line(int socket_descriptor, const char *line);
int md5_hex(const unsigned char *data, size_t length, char output[33]);
int md5_file(const char *path, char output[33]);
void split_md5(const char *md5, char *letters, char *digits);
int valid_alnum(const char *text);
int valid_port(const char *text);
#endif
