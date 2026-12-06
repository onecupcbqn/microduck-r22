#ifndef DUCK_BOOT_STORE_H
#define DUCK_BOOT_STORE_H
#include <stdbool.h>
#include <stdint.h>
#define BOOT_PAGE_BYTES 2048u
#define BOOT_STORE_BYTES (2u*BOOT_PAGE_BYTES)
#define BOOT_HEADER_BYTES 16u
#define BOOT_SLOTS ((BOOT_PAGE_BYTES-BOOT_HEADER_BYTES)/8u)
typedef struct {
    void *user;
    bool (*read)(void *,uint32_t,uint8_t *,uint16_t);
    bool (*program64)(void *,uint32_t,uint64_t);
    bool (*erase_page)(void *,uint32_t);
} boot_store_ops;
typedef enum {BOOT_OK,BOOT_UNPROVISIONED,BOOT_CORRUPT,BOOT_IO,BOOT_EXHAUSTED,BOOT_NOT_BLANK,BOOT_DEFERRED} boot_result;
/* Relative addresses cover ONLY the two reserved pages. No automatic factory
 * reset, no communication command for erase/provision. Full-chip erase or
 * restoring old NVM requires commissioning a new trust epoch separately. */
boot_result boot_store_provision(boot_store_ops,bool factory_authorized);
boot_result boot_store_next(boot_store_ops,uint32_t *);
#endif
