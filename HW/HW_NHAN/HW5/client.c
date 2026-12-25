#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>

static int send_and_receive(int client_socket,
                            const struct sockaddr_in *server_address,
                            const char *message,
                            char *reply_buffer,
                            size_t reply_capacity)
{
    ssize_t sent_count = sendto(client_socket,
                                message,
                                strlen(message),
                                0,
                                (const struct sockaddr *)server_address,
                                sizeof(*server_address));
    if (sent_count < 0)
    {
        perror("sendto");
        return -1;
    }
    ssize_t received_count = recvfrom(client_socket,
                                      reply_buffer,
                                      reply_capacity - 1,
                                      0,
                                      NULL,
                                      NULL);
    if (received_count < 0)
    {
        perror("recvfrom");
        return -1;
    }
    reply_buffer[received_count] = '\0';
    return 0;
}

static int read_input_line(char *input_buffer, size_t buffer_capacity)
{
    if (fgets(input_buffer, (int)buffer_capacity, stdin) == NULL)
        return -1;
    input_buffer[strcspn(input_buffer, "\r\n")] = '\0';
    return 0;
}

int main(int argc, char *argv[])
{

    int port_number = argc == 3 ? parse_port(argv[2]) : -1;
    if (port_number < 0)
    {
        fprintf(stderr, "Usage: %s <IPv4> <port>\n", argv[0]);
        return 1;
    }

    struct sockaddr_in server_address;
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons((unsigned short)port_number);

    if (inet_pton(AF_INET, argv[1], &server_address.sin_addr) != 1)
    {
        fprintf(stderr, "Invalid IPv4 address\n");
        return 1;
    }

    int client_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (client_socket < 0)
    {
        perror("socket");
        return 1;
    }

    struct timeval receive_timeout = {.tv_sec = 3, .tv_usec = 0};

    if (setsockopt(client_socket,
                   SOL_SOCKET,
                   SO_RCVTIMEO,
                   &receive_timeout,
                   sizeof(receive_timeout)) == -1)
    {
        perror("setsockopt");
        close(client_socket);
        return 1;
    }

    char username[BUFFER_SIZE];
    char password[BUFFER_SIZE];
    char input_message[BUFFER_SIZE];
    char reply_message[BUFFER_SIZE];

    while (1)
    {
        printf("username: ");
        fflush(stdout);
        if (read_input_line(username, sizeof(username)) != 0)
        {
            close(client_socket);
            return 0;
        }
        if (send_and_receive(client_socket,
                             &server_address,
                             username,
                             reply_message,
                             sizeof(reply_message)) != 0)
        {
            close(client_socket);
            return 1;
        }
        if (strcmp(reply_message, "Insert password") != 0)
        {
            puts(reply_message);
            continue;
        }

        printf("password: ");
        fflush(stdout);
        if (read_input_line(password, sizeof(password)) != 0)
        {
            close(client_socket);
            return 0;
        }
        if (send_and_receive(client_socket,
                             &server_address,
                             password,
                             reply_message,
                             sizeof(reply_message)) != 0)
        {
            close(client_socket);
            return 1;
        }
        puts(reply_message);
        if (strcmp(reply_message, "OK") == 0)
            break;
    }

    while (1)
    {
        if (read_input_line(input_message, sizeof(input_message)) != 0)
        {
            strcpy(input_message, "bye");
        }
        if (send_and_receive(client_socket,
                             &server_address,
                             input_message,
                             reply_message,
                             sizeof(reply_message)) != 0)
        {
            close(client_socket);
            return 1;
        }
        puts(reply_message);
        if (strcmp(input_message, "bye") == 0 || input_message[0] == '\0')
            break;
    }
    close(client_socket);
    return 0;
}
