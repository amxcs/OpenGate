#ifndef OPENGATE_ECC_POLICY_H
#define OPENGATE_ECC_POLICY_H
#include <stdbool.h>
#include <stdint.h>
#include "opengate_ecc_layout.h"
#include "opengate_builtin.h"

/* Policy is for the built-in card image (opengate_builtin_data.inc) only.
 * It is reset on firmware MCU boot; IOP reset must not re-arm it. */
typedef struct {
    bool armed;
    bool payload_seen;
} opengate_ecc_policy_t;

#define OPENGATE_ECC_POLICY_INIT { true, false }

static inline void opengate_ecc_policy_observe(opengate_ecc_policy_t *p, uint32_t sector)
{
    if (opengate_builtin_has_irx()) {
        if (sector == OPENGATE_IRX_BASE_PAGE) p->payload_seen = true;
        uint32_t last_irx_page = OPENGATE_IRX_BASE_PAGE + opengate_builtin_irx_pages() - 1;
        /* End the raw-read phase, but keep the built-in card for ELF reads. */
        if (sector >= last_irx_page && p->payload_seen) p->armed = false;
    } else {
        if (sector == OPENGATE_PAYLOAD_FIRST_PAGE) p->payload_seen = true;
        if (sector == OPENGATE_RESTORE_LAST_PAGE && p->payload_seen) p->armed = false;
    }
}
#endif
