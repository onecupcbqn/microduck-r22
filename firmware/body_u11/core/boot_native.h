#ifndef MICRODUCK_BOOT_NATIVE_H
#define MICRODUCK_BOOT_NATIVE_H
#include "boot_store.h"
/* Same journal format and conservative commit policy as boot_store_next.
 * This target adapter reads mapped Flash directly; write/erase retain checked
 * callbacks. A bus fault while reading Flash is a target HardFault, not a fake
 * successful read. No auto-provisioning or rollback of consumed slots.
 */
boot_result boot_native_next(boot_store_ops,const volatile uint32_t *,uint32_t *);
/* Boot: append an epoch and return the most recent committed rail setpoint
 * (0 means use commissioning default). Save: append changed qualified mV;
 * call only after measured settling and with exclusive quiet bus + UART off.
 * An unchanged value does not cause a flash write. If erase_page is NULL
 * on save, a nonblank rollover returns BOOT_DEFERRED before any mutation.
 * On boot, a verified fresh record permits pre-erasing the retired page. 
 * Epoch numbers may skip a slot following a settings commit. */
boot_result boot_native_append(boot_store_ops,const volatile uint32_t *,
                               uint32_t *epoch,uint16_t *setting_mv,bool save);
#endif
