/* MMCEMAN's ACK policy, with a bounded polling completion path.
 * The ROM MC session keeps other SIO2 clients parked. Only SIO2's own
 * interrupt sources are masked during the transfer; CPU IRQs stay enabled.
 * No ROM worker request is queued, so its event flags remain untouched.
 */
#define MMCE_REG(a) (*(volatile uint32_t *)(a))
#define MMCE_CTRL MMCE_REG(0xbf808268u)
#define MMCE_STAT MMCE_REG(0xbf80826cu)
#define MMCE_INTR MMCE_REG(0xbf808280u)
#define MMCE_DMA_CHCR MMCE_REG(0xbf801558u)
#define MMCE_GET_TIME ((int (*)(uint32_t *))0x00010168u)

static __attribute__((noinline)) int mmce_transfer(sio2_transfer_data_t *td) {
    uint32_t start[2], now[2];
    uint32_t saved=MMCE_CTRL;
    int ok=0;
    /* No TX DMA is used by this read-only client. */
    MMCE_CTRL=0xacu; /* reset state/FIFOs, ACK timeout off, SIO2 IRQs off */
    MMCE_INTR=3u;
    for (uint32_t i=0; i<4u; ++i) {
        MMCE_REG(0xbf808240u+i*8u)=td->port_ctrl1[i];
        MMCE_REG(0xbf808244u+i*8u)=td->port_ctrl2[i];
    }
    for (uint32_t i=0; i<16u; ++i) MMCE_REG(0xbf808200u+i*4u)=td->regdata[i];
    for (uint32_t i=0; i<td->in_size; ++i)
        *(volatile uint8_t *)0xbf808260u=td->in[i];
    if (MMCE_GET_TIME(start)<0) goto done;
    if (td->out_dma.addr) {
        MMCE_REG(0xbf801550u)=(uint32_t)td->out_dma.addr&0x00ffffffu;
        MMCE_REG(0xbf801554u)=(td->out_dma.count<<16)|td->out_dma.size;
        MMCE_DMA_CHCR=0x41000200u; /* same as ROM sceSetSliceDMA(12,...,0) + start */
    }
    MMCE_CTRL=0xa1u;
    for (;;) {
        /* STAT6C idle is independent of interrupt enables. INTR status is
         * unsuitable here: this polling path masks SIO2 interrupt sources.
         * Require DMA drain as well before reading/reusing the buffer. */
        if ((MMCE_STAT&0x1000u) && (!td->out_dma.addr || !(MMCE_DMA_CHCR&0x01000000u))) {
            ok=1;
            break;
        }
        if (MMCE_GET_TIME(now)<0 || (uint32_t)(now[0]-start[0])>=73728000u)
            break; /* two seconds at the IOP system clock; handles low-word wrap */
    }
done:
    td->stat6c=MMCE_STAT;
    td->stat70=MMCE_REG(0xbf808270u);
    td->stat74=MMCE_REG(0xbf808274u);
    if (ok) {
        for (uint32_t i=0; i<td->out_size; ++i)
            td->out[i]=*(volatile uint8_t *)0xbf808264u;
    }
    /* Stop a partial DMA before the caller can reuse its buffer. */
    if (td->out_dma.addr) MMCE_DMA_CHCR=0;
    MMCE_CTRL=0xacu;
    MMCE_INTR=3u;
    MMCE_CTRL=saved|0xcu;
    return ok ? 1 : 0;
}
