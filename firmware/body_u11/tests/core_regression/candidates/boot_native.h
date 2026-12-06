#ifndef MICRODUCK_BOOT_NATIVE_H
#define MICRODUCK_BOOT_NATIVE_H
#include "boot_store.h"
/* Same journal format and conservative commit policy as boot_store_next.
 * This target adapter reads mapped Flash directly; write/erase retain checked
 * callbacks. A bus fault while reading Flash is a target HardFault, not a fake
 * successful read. No auto-provisioning or rollback of consumed slots.
 */
boot_result boot_native_next(boot_store_ops,const volatile uint32_t *,uint32_t *);
#endif
