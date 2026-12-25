#define _POSIX_C_SOURCE 200809L
#include "protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <openssl/sha.h>

#define MAX_ACCOUNTS 200
#define MAX_SESSIONS 100

#define NAME_SIZE 128
#define PASSWORD_SIZE 128

typedef struct
{
    char username[NAME_SIZE];
    char password[PASSWORD_SIZE];
    int status;
    int wrong_password_count;
} Account;

typedef enum
{
    SESSION_WAIT_USERNAME,
    SESSION_WAIT_PASSWORD,
    SESSION_LOGGED_IN
} SessionState;

typedef struct
{
    int is_active;
    struct sockaddr_in client_address;
    SessionState state;
    int account_index;
} ClientSession;

static Account accounts[MAX_ACCOUNTS];
static int account_count = 0;
static ClientSession sessions[MAX_SESSIONS];

static volatile sig_atomic_t server_running = 1;

static void stop_server(int signal_number)
{
    (void)signal_number;
    server_running = 0;
}

static int load_accounts(void)
{
    FILE *account_file = fopen("account.txt", "r");
    if (account_file == NULL)
    {
        perror("account.txt");
        return -1;
    }
    account_count = 0;
    while (account_count < MAX_ACCOUNTS &&
           fscanf(account_file, "%127s %127s %d",
                  accounts[account_count].username,
                  accounts[account_count].password,
                  &accounts[account_count].status) == 3)
    {
        accounts[account_count].wrong_password_count = 0;
        account_count++;
    }
    fclose(account_file);
    return 0;
}

static int save_accounts(void)
{
    FILE *account_file = fopen("account.txt", "w");
    if (account_file == NULL)
        return -1;
    for (int index = 0; index < account_count; index++)
    {
        if (fprintf(account_file, "%s %s %d\n", accounts[index].username,
                    accounts[index].password, accounts[index].status) < 0)
        {
            fclose(account_file);
            return -1;
        }
    }
    return fclose(account_file) == 0 ? 0 : -1;
}

static int find_account(const char *username)
{
    for (int index = 0; index < account_count; index++)
    {
        if (strcmp(accounts[index].username, username) == 0)
            return index;
    }
    return -1;
}

static ClientSession *find_or_create_session(const struct sockaddr_in *client_address)
{
    for (int index = 0; index < MAX_SESSIONS; index++)
    {
        if (sessions[index].is_active &&
            same_endpoint(&sessions[index].client_address, client_address))
            return &sessions[index];
    }
    for (int index = 0; index < MAX_SESSIONS; index++)
    {
        if (!sessions[index].is_active)
        {
            sessions[index].is_active = 1;
            sessions[index].client_address = *client_address;
            sessions[index].state = SESSION_WAIT_USERNAME;
            sessions[index].account_index = -1;
            return &sessions[index];
        }
    }
    return NULL;
}

static void reset_session(ClientSession *session)
{
    session->state = SESSION_WAIT_USERNAME;
    session->account_index = -1;
}

static void sha256_to_hex(const char *input_text, char output_hex[65])
{
    unsigned char hash_bytes[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char *)input_text, strlen(input_text), hash_bytes);
    for (int index = 0; index < SHA256_DIGEST_LENGTH; index++)
    {

        snprintf(output_hex + 2 * index,
                 3,
                 "%02x",
                 hash_bytes[index]);
    }
    output_hex[64] = '\0';
}

static void reply_to_client(int server_socket, const struct sockaddr_in *client_address,
                            const char *reply_text)
{
    sendto(server_socket,
           reply_text,
           strlen(reply_text),
           0,
           (const struct sockaddr *)client_address,
           sizeof(*client_address));
}

static void handle_message(int server_socket, ClientSession *session, const char *message)
{
    int account_index = session->account_index;

    if (session->state == SESSION_WAIT_USERNAME)
    {
        account_index = find_account(message);

        if (account_index < 0)
        {
            reply_to_client(server_socket, &session->client_address, "Not OK");
            return;
        }
        session->account_index = account_index;
        session->state = SESSION_WAIT_PASSWORD;
        reply_to_client(server_socket, &session->client_address, "Insert password");
        return;
    }

    if (session->state == SESSION_WAIT_PASSWORD)
    {
        if (account_index < 0 || account_index >= account_count)
        {
            reset_session(session);
            reply_to_client(server_socket, &session->client_address, "Not OK");
            return;
        }
        Account *account = &accounts[account_index];

        if (account->status == 0)
        {
            reset_session(session);
            reply_to_client(server_socket, &session->client_address, "Account not ready");
            return;
        }

        if (strcmp(account->password, message) == 0)
        {
            account->wrong_password_count = 0;
            session->state = SESSION_LOGGED_IN;
            reply_to_client(server_socket, &session->client_address, "OK");
            return;
        }

        account->wrong_password_count++;
        reset_session(session);
        if (account->wrong_password_count >= 3)
        {
            account->status = 0;
            if (save_accounts() != 0)
                perror("save_accounts");
            reply_to_client(server_socket, &session->client_address, "Account is blocked");
        }
        else
        {
            reply_to_client(server_socket, &session->client_address, "Not OK");
        }
        return;
    }

    if (strcmp(message, "bye") == 0 || message[0] == '\0')
    {
        char goodbye_message[NAME_SIZE + 16];
        snprintf(goodbye_message, sizeof(goodbye_message), "Goodbye %s",
                 accounts[account_index].username);
        reply_to_client(server_socket, &session->client_address, goodbye_message);
        session->is_active = 0;
        reset_session(session);
        return;
    }
    if (!is_alphanumeric_string(message))
    {
        reply_to_client(server_socket, &session->client_address, "Error");
        return;
    }
    char hash_hex[65];
    sha256_to_hex(message, hash_hex);
    reply_to_client(server_socket, &session->client_address, hash_hex);
}

int main(int argc, char *argv[])
{
    int port_number = argc == 2 ? parse_port(argv[1]) : -1;
    if (port_number < 0)
    {
        fprintf(stderr, "Usage: %s <port 1..65535>\n", argv[0]);
        return 1;
    }
    if (load_accounts() != 0)
        return 1;

    int server_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (server_socket < 0)
    {
        perror("socket");
        return 1;
    }

    struct sockaddr_in server_address;
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_port = htons((unsigned short)port_number);
    server_address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(server_socket,
             (struct sockaddr *)&server_address,
             sizeof(server_address)) < 0)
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

    printf("UDP authentication server listening on port %d\n", port_number);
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

        ClientSession *session = find_or_create_session(&sender_address);
        if (session == NULL)
        {

            reply_to_client(server_socket, &sender_address, "Error: too many clients");
            continue;
        }
        handle_message(server_socket, session, message_buffer);
    }
    close(server_socket);
    return 0;
}
