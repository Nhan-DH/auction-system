#include "protocol.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int is_alphanumeric_string(const char *message)
{

    if (message == NULL || message[0] == '\0')
        return 0;

    for (size_t index = 0;
         message[index] != '\0';
         index++)
    {
        unsigned char character =
            (unsigned char)message[index];

        if (!((character >= 'A' && character <= 'Z') ||
              (character >= 'a' && character <= 'z') ||
              (character >= '0' && character <= '9')))
        {
            return 0;
        }
    }

    return 1;
}

int parse_port(const char *port_text)
{

    if (port_text == NULL || port_text[0] == '\0')
        return -1;

    char *end_pointer;

    long port_number = strtol(port_text, &end_pointer, 10);

    if (*end_pointer != '\0')
        return -1;

    if (port_number < 1 || port_number > 65535)
        return -1;

    return (int)port_number;
}

int same_endpoint(
    const struct sockaddr_in *first,
    const struct sockaddr_in *second)
{
    return first->sin_family == second->sin_family &&
           first->sin_port == second->sin_port &&
           first->sin_addr.s_addr == second->sin_addr.s_addr;
}
