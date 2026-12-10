/* Read-only MMCE protocol adapter. Packet layouts follow mmceman
 * de28936fdf45fe445554cfa0b8f058b05fa8212f (mmce_fs.c/mmce_sio2.c).
 * Sony ROM SIO2MAN owns bus synchronization; mmce_transport.h performs
 * bounded transfers with the MMCEMAN ACK policy.
 * No iomanX, FILEXIO, driver hooks or IOP reset are installed here.
 */
#include <sio2man.h>
#include "mmce_transport.h"
#define MMCE_CHUNK 16384u
#define ROM_SIO2_MC_INIT ((void (*)(void))(*(volatile uint32_t *)(og_sio_name+8u+24u*4u)))
#define ROM_SIO2_TRANSFER ((int (*)(sio2_transfer_data_t *))(*(volatile uint32_t *)(og_sio_name+8u+25u*4u)))
#define ROM_SIO2_RESET ((void (*)(void))(*(volatile uint32_t *)(og_sio_name+8u+26u*4u)))
static uint8_t mmce_cache[MMCE_CHUNK] __attribute__((aligned(64)));
static uint32_t mmce_length, mmce_position, mmce_cache_base, mmce_cache_size;
static int mmce_fd, mmce_active;
/* Captured before fallback; emitted only after the SIO2 session is released. */
static volatile uint32_t mmce_debug[10];
static uint32_t mmce_open_reason;

static int mmce_rom_supported(void) {
    const volatile uint32_t *exports = (const volatile uint32_t *)(og_sio_name+8u);
    mmce_debug[0]=*(volatile uint32_t *)(og_sio_name-4u);
    mmce_debug[1]=*(volatile uint32_t *)og_sio_name;
    mmce_debug[2]=*(volatile uint32_t *)(og_sio_name+4u);
    mmce_debug[3]=exports[24]; mmce_debug[4]=exports[25]; mmce_debug[5]=exports[26];
    return mmce_debug[0]==0x102u && mmce_debug[1]==0x326f6973u &&
           mmce_debug[2]==0x006e616du && mmce_debug[3]==og_sio_name-0x280u &&
           mmce_debug[4]==og_sio_name-0x1e0u && mmce_debug[5]==og_sio_name-0x188u &&
           *(volatile uint32_t *)0x109bcu==0x61626874u &&
           *(volatile uint32_t *)0x109c0u==0x00006573u &&
           *(volatile uint32_t *)(0x109c4u+34u*4u)==0x10168u;
}

static void mmce_td_init(sio2_transfer_data_t *td) {
    uint32_t *p = (uint32_t *)td;
    for (uint32_t i=0; i<sizeof(*td)/4u; ++i) p[i]=0;
    /* Physical slot1 is SIO2 port2; same clock/ACK settings as MMCEMAN. */
    td->port_ctrl1[2] = 0xff020005u;
    td->port_ctrl2[2] = 0x0005ffffu;
}

/* Caller owns the ROM SIO2 MC session for the whole multi-packet command. */
static int mmce_pio(uint8_t *tx, uint32_t nt, uint8_t *rx, uint32_t nr) {
    sio2_transfer_data_t td;
    mmce_td_init(&td);
    td.regdata[0] = 2u | 0x40u | (nt<<8) | (nr<<18);
    td.in_size=nt; td.out_size=nr; td.in=tx; td.out=rx;
    for (uint32_t i=0; i<nr; ++i) rx[i]=0;
    int result=mmce_transfer(&td);
    mmce_debug[6]=(uint32_t)result;
    mmce_debug[7]=td.stat6c;
    uint32_t value=0;
    for (uint32_t i=0; i<nr && i<4u; ++i) value|=(uint32_t)rx[i]<<(i*8u);
    mmce_debug[8]=value;
    mmce_debug[9]=(nt<<16)|nr;
    return result==1 && !(td.stat6c&0x8000u) ? 0 : -1;
}

static int mmce_seek(uint32_t offset, uint8_t whence) {
    uint8_t tx[9]={0x8b,0x44,0xff,0,0,0,0,0,0}, rx[14];
    tx[3]=(uint8_t)mmce_fd;
    tx[4]=offset>>24; tx[5]=offset>>16; tx[6]=offset>>8; tx[7]=offset; tx[8]=whence;
    ROM_SIO2_MC_INIT();
    int result=mmce_pio(tx,9,rx,14);
    ROM_SIO2_RESET();
    if (result<0 || rx[1]!=0xaa) return -1;
    uint32_t pos=((uint32_t)rx[9]<<24)|((uint32_t)rx[10]<<16)|((uint32_t)rx[11]<<8)|rx[12];
    if (pos>0x7fffffffu) return -1;
    mmce_position=pos;
    return (int)pos;
}

static int mmce_close(void) {
    uint8_t tx[6]={0x8b,0x41,0xff,0,0xff,0xff}, rx[6];
    tx[3]=(uint8_t)mmce_fd;
    ROM_SIO2_MC_INIT();
    int result=mmce_pio(tx,6,rx,6);
    ROM_SIO2_RESET();
    mmce_active=0;
    return result<0 || rx[1]!=0xaa || rx[4]!=0 ? -1 : 0;
}

static int mmce_read(uint8_t *buffer, uint32_t size) {
    uint8_t tx[10]={0x8b,0x42,0xff,0,0,0,0,0,0,0xff}, rx[10];
    if (!size || size>MMCE_CHUNK || ((uint32_t)buffer&3u)) return -1;
    tx[4]=(uint8_t)mmce_fd;
    tx[5]=size>>24; tx[6]=size>>16; tx[7]=size>>8; tx[8]=size;
    ROM_SIO2_MC_INIT();
    int result=mmce_pio(tx,10,rx,10);
    if (result<0 || rx[1]!=0xaa || rx[9]!=0) {result=-1; goto read_done;}
    for (uint32_t done=0; done<size;) {
        sio2_transfer_data_t td;
        mmce_td_init(&td);
        uint32_t elements=(size-done)/256u;
        if (elements>16u) elements=16u;
        if (elements) {
            for (uint32_t i=0; i<elements; ++i) td.regdata[i]=2u|0x40u|0x20u|(256u<<18);
            td.out_dma.addr=buffer+done; td.out_dma.size=64; td.out_dma.count=elements;
            done+=elements*256u;
        } else {
            uint32_t n=size-done;
            td.regdata[0]=2u|0x40u|(n<<18);
            td.out_size=n; td.out=buffer+done;
            done+=n;
        }
        if (mmce_transfer(&td)!=1 || (td.stat6c&0x8000u)) {result=-1; goto read_done;}
    }
    result=mmce_pio(tx,0,rx,6);
    if (result==0) {
        uint32_t received=((uint32_t)rx[1]<<24)|((uint32_t)rx[2]<<16)|((uint32_t)rx[3]<<8)|rx[4];
        if (received!=size) result=-1;
    }
read_done:
    ROM_SIO2_RESET();
    return result;
}

static int mmce_open(void) {
    uint8_t tx[5]={0x8b,0x40,0xff,0,0xff}, rx[3];
    static uint8_t name[]="/BOOT/BOOT.ELF";
    mmce_active=0; mmce_cache_size=0;
    for (uint32_t i=0; i<10u; ++i) mmce_debug[i]=0;
    mmce_open_reason=1;
    if (!mmce_rom_supported()) return -1;
    ROM_SIO2_MC_INIT();
    mmce_open_reason=2;
    int result=mmce_pio(tx,5,rx,2);
    if (result==0) {
        mmce_open_reason=3;
        if (rx[1]==0xaa) {
            mmce_open_reason=4;
            result=mmce_pio(name,sizeof(name),rx,0);
            if (result==0) {
                mmce_open_reason=5;
                result=mmce_pio(tx,0,rx,3);
                if (result==0) {
                    mmce_open_reason=6;
                    if (rx[1]!=0xff) {mmce_fd=rx[1]; mmce_active=1;}
                }
            }
        }
    }
    ROM_SIO2_RESET();
    if (!mmce_active) return -1;
    mmce_open_reason=7;
    int length=mmce_seek(0,2);
    if (length<52 || (uint32_t)length>(131072u-60000u)*512u || mmce_seek(0,0)!=0) {
        uint32_t failed[4];
        for (uint32_t i=0; i<4u; ++i) failed[i]=mmce_debug[6u+i];
        mmce_close();
        for (uint32_t i=0; i<4u; ++i) mmce_debug[6u+i]=failed[i];
        return -2;
    }
    mmce_length=(uint32_t)length;
    mmce_open_reason=0;
    return 0;
}

static int mmce_read_page(uint32_t page, uint8_t *buffer) {
    uint32_t pos=page*512u;
    if (page>=(131072u-60000u) || pos>=mmce_length) return -1;
    if (!mmce_cache_size || pos<mmce_cache_base || pos>=mmce_cache_base+mmce_cache_size) {
        uint32_t base=pos&~(MMCE_CHUNK-1u);
        uint32_t size=mmce_length-base;
        if (size>MMCE_CHUNK) size=MMCE_CHUNK;
        mmce_cache_size=0;
        if (mmce_position!=base && mmce_seek(base,0)!=(int)base) return -1;
        if (mmce_read(mmce_cache,size)<0) return -1;
        mmce_position=base+size; mmce_cache_base=base; mmce_cache_size=size;
    }
    uint32_t left=mmce_length-pos;
    if (left>512u) left=512u;
    for (uint32_t i=0; i<512u; ++i) buffer[i]=i<left ? mmce_cache[pos-mmce_cache_base+i] : 0;
    return 0;
}

static int mmce_finish(int loaded) {
    int result=0;
    /* Ensure firmware's MMCE EOF watcher sees EOF, including trailing ELF data. */
    if (loaded>=0 && mmce_position!=mmce_length) {
        if (mmce_seek(mmce_length-1u,0)<0 || mmce_read(mmce_cache,1)<0) result=-1;
    }
    if (mmce_close()<0) result=-1;
    return result;
}

/* SIO2 lock is already released. Do not call MCMAN from inside a command. */
static void mmce_report_open_failure(void *marker) {
    if (!mmce_open_reason) return;
    READ_RAW_PAGE(0,0,59560u+mmce_open_reason,marker);
    for (uint32_t field=0; field<10u; ++field) {
        uint32_t value=mmce_debug[field];
        for (uint32_t digit=0; digit<8u; ++digit)
            READ_RAW_PAGE(0,0,54000u+field*128u+digit*16u+((value>>(digit*4u))&15u),marker);
    }
}
