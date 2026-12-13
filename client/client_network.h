#ifndef AURA_CLIENT_NETWORK_H
#define AURA_CLIENT_NETWORK_H
#include "common.h"
bool connection_init(Str ip, int port);
bool connection_change(Str ip, int port);
Str connection_host(void);
int connection_port(void);
void connection_close(void);
void connection_poll(void);
bool connection_send(J *message);
#endif
