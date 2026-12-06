#pragma once
#include "body.h"
#define RUNTIME_DIR "/run/r22-body"
#define TICKET_PATH RUNTIME_DIR "/session"
#define SOCK_PATH RUNTIME_DIR "/control"
bool load_ticket(struct ticket *);
bool save_ticket(const struct ticket *);
bool storage_safe(const char *mountinfo,const char *swaps);
int final_exchange(struct bus *,const struct ticket *);
int late_poweroff(void);
int daemon_main(void);
