#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <signal.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>

typedef struct
{
    int is_active;
    struct sockaddr_in address;
} ClientSlot;

static volatile sig_atomic_t server_running = 1;

static void stop_server(int signal_number)
{
    (void)signal_number;
    server_running = 0;
}

static int find_client(const ClientSlot client_slots[], const struct sockaddr_in *address)
{
    for (int index = 0; index < MAX_CLIENTS; index++)
    {
        if (client_slots[index].is_active &&
            same_endpoint(&client_slots[index].address, address))
            return index;
    }
    return -1;
}

static int register_client(ClientSlot client_slots[], const struct sockaddr_in *address)
{

    int old_index = find_client(client_slots, address);
    if (old_index >= 0)
        return old_index;

    for (int index = 0; index < MAX_CLIENTS; index++)
    {
        if (!client_slots[index].is_active)
        {
            client_slots[index].is_active = 1;
            client_slots[index].address = *address;
            return index;
        }
    }
    return -1;
}

int main(int argc, char *argv[])
{

    int port_number = argc == 2 ? parse_port(argv[1]) : -1;
    if (port_number < 0)
    {
        fprintf(stderr, "Usage: %s <port 1..65535>\n", argv[0]);
        return 1;
    }

    int server_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (server_socket < 0)
    {
        perror("socket");
        return 1;
    }

    struct sockaddr_in server_address;
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = htonl(INADDR_ANY);
    server_address.sin_port = htons((unsigned short)port_number);

    if (bind(server_socket, (struct sockaddr *)&server_address, sizeof(server_address)) < 0)
    {
        perror("bind");
        close(server_socket);
        return 1;
    }

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = stop_server;
    sigemptyset(&action.sa_mask);

    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    ClientSlot client_slots[MAX_CLIENTS] = {0};
    printf("UDP chat server listening on port %d\n", port_number);
    fflush(stdout);

    while (server_running)
    {
        char message_buffer[BUFFER_SIZE];
        struct sockaddr_in sender_address;
        socklen_t sender_length = sizeof(sender_address);

        ssize_t bytes_received = recvfrom(server_socket,
                                          message_buffer,
                                          sizeof(message_buffer) - 1,
                                          0,
                                          (struct sockaddr *)&sender_address,
                                          &sender_length);
        if (bytes_received < 0)
        {

            if (!server_running)
                break;
            continue;
        }

        message_buffer[bytes_received] = '\0';

        if (strcmp(message_buffer, "__HELLO__") == 0)
        {
            int slot = register_client(client_slots, &sender_address);
            if (slot < 0)
            {
                const char *error_text = "Error: Server full";

                sendto(server_socket,
                       error_text,
                       strlen(error_text),
                       0,
                       (struct sockaddr *)&sender_address,
                       sender_length);
            }
            continue;
        }

        int sender_index = find_client(client_slots, &sender_address);

        if (sender_index < 0)
            sender_index = register_client(client_slots, &sender_address);

        if (sender_index < 0)
            continue;

        if (strcmp(message_buffer, "@") == 0 || strcmp(message_buffer, "#") == 0)
        {
            client_slots[sender_index].is_active = 0;
            continue;
        }

        if (!is_alphanumeric_string(message_buffer))
        {

            const char *error_text = "Loi: Xau chua ky tu khong hop le!";
            sendto(server_socket,
                   error_text,
                   strlen(error_text),
                   0,
                   (struct sockaddr *)&sender_address,
                   sender_length);
            continue;
        }

        char ip_string[INET_ADDRSTRLEN];

        inet_ntop(AF_INET,
                  &sender_address.sin_addr,
                  ip_string,
                  sizeof(ip_string));

        unsigned int sender_port = ntohs(sender_address.sin_port);
        printf("[Client %d (%s:%u)]: %s\n", sender_index + 1,
               ip_string, sender_port, message_buffer);
        fflush(stdout);

        char forwarded_message[BUFFER_SIZE + 128];
        snprintf(forwarded_message, sizeof(forwarded_message), "[%s:%u]: %s",
                 ip_string, sender_port, message_buffer);

        for (int receiver_index = 0; receiver_index < MAX_CLIENTS; receiver_index++)
        {
            if (receiver_index != sender_index && client_slots[receiver_index].is_active)
            {
                sendto(server_socket,
                       forwarded_message,
                       strlen(forwarded_message),
                       0,
                       (struct sockaddr *)&client_slots[receiver_index].address,
                       sizeof(client_slots[receiver_index].address));
            }
        }
    }

    close(server_socket);
    return 0;
}
