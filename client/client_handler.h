#ifndef AURA_CLIENT_HANDLER_H
#define AURA_CLIENT_HANDLER_H
#include "protocol.h"
#include "client_state.h"

// The presentation layer registers callbacks. No widget or socket types cross this interface.
typedef struct {
    void (*state_changed)(bool reset_view);
    void (*message)(Str message);
    void (*image)(Str id, Str encoded);
    void (*auth_result)(Field field, Str error);
} ClientEvents;
void client_poll(void);
void client_observe(ClientEvents events);
void client_receive(J *message);
void client_disconnected(void);
void client_action(Str name, Str id);
void client_bid(Str id, Int price);
void client_create(const RoomSpec *room);
bool client_auth(bool registration, const Identity *user, Str password);
bool client_configure(Str ip, int port);
Str client_host(void);
int client_port(void);
#endif
