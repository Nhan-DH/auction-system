#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <netinet/in.h>
#define BUFFER_SIZE 2048
#define MAX_CLIENTS 2

int is_alphanumeric_string(const char *message);

int parse_port(const char *port_text);

int same_endpoint(const struct sockaddr_in *first, const struct sockaddr_in *second);
#endif
