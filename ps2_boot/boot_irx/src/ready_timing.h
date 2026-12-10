/* Early timing only. Card traffic starts AFTER the EE->IOP observation ACK.
 * The original x52 wait loops, ELF transport and final SDK protocol are kept.
 * bits23:20 carry nibbles, preserving SIFINIT (MSFLAG bit16).
 */
#define READY_DATA_FLAG 0x40000000u
#define READY_DATA_CLEAR 0x40f00000u
#define READY_OBSERVED_ACK 0x0800u
#define READY_NIBBLE_ACK 0x2000u
#define READY_DONE_FLAG 0x01000000u
#define READY_TRACE_BASE 57024u

static __attribute__((noinline)) uint32_t ready_clock(void) {
    uint32_t clock[2];
    ((int (*)(void *))0x00010168u)(clock); /* G3 THBASE ordinal 34 */
    return clock[0];
}

static __attribute__((noinline)) int ready_diagnostic(void *marker, const uint32_t *stats) {
    /* First actions after successful sample: clear old nibble state, then ACK.
     * No MCMAN call or read marker is allowed before this ACK. */
    SIF_SET_MSFLAG(READY_DATA_CLEAR | READY_DONE_FLAG);
    SIF_SET_SMFLAG(READY_OBSERVED_ACK);
    READ_RAW_PAGE(0,0,59327u,marker);
    for (uint32_t index=0; index<24u; ++index) {
        uint32_t flags=0, budget=4000000u;
        while (budget && !((flags=SIF_GET_MSFLAG()) & READY_DATA_FLAG)) --budget;
        if (!budget) {
            READ_RAW_PAGE(0,0,59329u,marker);
            return -1;
        }
        uint32_t page=READY_TRACE_BASE + index*16u + ((flags>>20)&15u);
        READ_RAW_PAGE(0,0,page,marker);
        SIF_SET_MSFLAG(READY_DATA_CLEAR);
        SIF_SET_SMFLAG(READY_NIBBLE_ACK);
    }
    uint32_t budget=4000000u;
    while (budget && !(SIF_GET_MSFLAG() & READY_DONE_FLAG)) --budget;
    if (!budget) {
        READ_RAW_PAGE(0,0,59330u,marker);
        return -1;
    }
    SIF_SET_MSFLAG(READY_DONE_FLAG);
    for (uint32_t field=0;field<4u;++field) {
        uint32_t value=stats[field];
        for (uint32_t digit=0;digit<8u;++digit)
            READ_RAW_PAGE(0,0,READY_TRACE_BASE+(field+3u)*128u+digit*16u+((value>>(4u*digit))&15u),marker);
    }
    READ_RAW_PAGE(0,0,59328u,marker);
    return 0;
}
