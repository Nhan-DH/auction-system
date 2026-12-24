#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <arpa/inet.h>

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

    const char *hello = "__HELLO__";
    sendto(client_socket,
           hello,
           strlen(hello),
           0,
           (struct sockaddr *)&server_address,
           sizeof(server_address));

    while (1)
    {
        fd_set read_sockets;
        FD_ZERO(&read_sockets);
        FD_SET(STDIN_FILENO, &read_sockets);
        FD_SET(client_socket, &read_sockets);

        int max_fd = client_socket > STDIN_FILENO ? client_socket : STDIN_FILENO;

        int ready_count = select(max_fd + 1,
                                 &read_sockets,
                                 NULL,
                                 NULL,
                                 NULL);

        if (ready_count < 0)
        {
            perror("select");
            close(client_socket);
            return 1;
        }

        if (FD_ISSET(client_socket, &read_sockets))
        {
            char incoming_message[BUFFER_SIZE + 128];

            ssize_t bytes_received = recvfrom(client_socket,
                                              incoming_message,
                                              sizeof(incoming_message) - 1,
                                              0,
                                              NULL,
                                              NULL);
            if (bytes_received >= 0)
            {
                incoming_message[bytes_received] = '\0';
                printf("%s\n", incoming_message);
                fflush(stdout);
            }
        }

        if (FD_ISSET(STDIN_FILENO, &read_sockets))
        {
            char input_message[BUFFER_SIZE];

            if (fgets(input_message, sizeof(input_message), stdin) == NULL)
                break;

            input_message[strcspn(input_message, "\r\n")] = '\0';

            sendto(client_socket,
                   input_message,
                   strlen(input_message),
                   0,
                   (struct sockaddr *)&server_address,
                   sizeof(server_address));
            if (strcmp(input_message, "@") == 0 || strcmp(input_message, "#") == 0)
                break;
        }
    }
    close(client_socket);
    return 0;
}
