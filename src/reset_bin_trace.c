#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include "pico.h"
#include "hardware/timer.h"
#include "ps2/ps2_cardman.h"
#include "ps2/card_emu/ps2_card_backend.h"
#include "ps2/mmceman/ps2_mmceman.h"
#include "sd.h"
#include "reset_bin_trace.h"

typedef struct {uint32_t us,event,value;} record_t;
typedef struct {record_t *records;uint32_t capacity,head,tail,dropped;} queue_t;
static record_t wire_records[512],main_records[32];
/* One producer per queue; core0 merges them when draining. No shared producer. */
static queue_t queues[2]={{main_records,32,0,0,0},{wire_records,512,0,0,0}};
static uint32_t last_busy,last_poll,last_retry,saved_lost[2],written;
static uint32_t last_page[2],page_count[2],sampled_pages[2],saved_sampled[2];
static char path[32];
static bool disabled;

void __not_in_flash_func(reset_bin_record)(uint32_t event,uint32_t value) {
    unsigned core=get_core_num();
    queue_t *q=&queues[core];
    uint32_t now=time_us_32();
    if(event==11 || event==12)__atomic_store_n(&last_busy,now,__ATOMIC_RELEASE);
    uint32_t h=__atomic_load_n(&q->head,__ATOMIC_RELAXED);
    uint32_t t=__atomic_load_n(&q->tail,__ATOMIC_ACQUIRE);
    if(event==11){
        /* OGLOG keeps the full page sequence. Keep the first16 reads after a
         * quiet interval here, plus key boot markers, and reserve128 wire
         * slots for control traffic even during a long ELF/FMCB read. */
        if(!last_page[core] || now-last_page[core]>=100000u)page_count[core]=0;
        last_page[core]=now;
        bool key=value==0 || value==59320 || value==59887;
        bool sample=page_count[core]++<16u || key;
        if(!sample || (core==1 && h-t>=q->capacity-128u)){
            uint32_t count=__atomic_load_n(&sampled_pages[core],__ATOMIC_RELAXED);
            __atomic_store_n(&sampled_pages[core],count+1u,__ATOMIC_RELAXED);
            return;
        }
    }
    if(h-t>=q->capacity){
        uint32_t lost=__atomic_load_n(&q->dropped,__ATOMIC_RELAXED);
        __atomic_store_n(&q->dropped,lost+1,__ATOMIC_RELAXED);return;
    }
    q->records[h&(q->capacity-1u)]=(record_t){now,event,value};
    __atomic_store_n(&q->head,h+1,__ATOMIC_RELEASE);
}

void __not_in_flash_func(reset_bin_wire)(uint32_t command,uint32_t now,uint32_t gap) {
    if(gap>=100000u) reset_bin_record(14,gap);
    if(command!=0x81) reset_bin_record(3,command);
    /* Periodic idle MCMAN polls must not indefinitely defer the drain. */
    if(command!=0x81)
        __atomic_store_n(&last_busy,now,__ATOMIC_RELEASE);
}

void __not_in_flash_func(reset_bin_subcommand)(uint32_t command) {
    uint32_t now=time_us_32();
    if(command==0x11 || command==0x12){
        if(now-last_poll<1000000u)return;
        last_poll=now;
    }else __atomic_store_n(&last_busy,now,__ATOMIC_RELEASE);
    /* Read/write data packets are represented by page records, not payload. */
    if(command!=0x42 && command!=0x43 && command!=0x23 && command!=0x81)
        reset_bin_record(4,command);
    if(command==0xf3)reset_bin_record(17,0xf300);
}

static bool peek(unsigned index,unsigned consumed,record_t *record) {
    queue_t *q=&queues[index];
    uint32_t t=__atomic_load_n(&q->tail,__ATOMIC_RELAXED);
    uint32_t h=__atomic_load_n(&q->head,__ATOMIC_ACQUIRE);
    if(consumed>=h-t)return false;
    *record=q->records[(t+consumed)&(q->capacity-1u)];return true;
}

void reset_bin_task(void) {
#ifdef OPENGATE_QUIET
    return; /* v136: no GATEB/OB2*.BIN binary logs are written to the SD card.
             * The in-RAM recording in reset_bin_record/wire/subcommand is
             * deliberately left alone: those run in the time-critical card
             * loop, and the validated build's timing includes them. */
#else
    uint32_t now=time_us_32(),last=__atomic_load_n(&last_busy,__ATOMIC_ACQUIRE);
    if(get_core_num()!=0 || disabled || ps2_card_active || !ps2_cardman_is_idle() ||
       mmceman_callback!=NULL || mmceman_op_in_progress ||
       !last || now-last<3000000u || (last_retry && now-last_retry<5000000u))return;
    record_t batch[32],a,b;
    unsigned consumed[2]={0,0},n=0;
    while(n<28){
        bool x=peek(0,consumed[0],&a),y=peek(1,consumed[1],&b);
        if(!x&&!y)break;
        unsigned selected=(!y || (x && (int32_t)(a.us-b.us)<=0))?0:1;
        batch[n++]=selected?b:a;consumed[selected]++;
    }
    uint32_t lost[2];
    for(unsigned i=0;i<2;i++){
        lost[i]=__atomic_load_n(&queues[i].dropped,__ATOMIC_ACQUIRE);
        if(lost[i]!=saved_lost[i])batch[n++]=(record_t){now,21u+i,lost[i]};
    }
    uint32_t sampled[2];
    for(unsigned i=0;i<2;i++){
        sampled[i]=__atomic_load_n(&sampled_pages[i],__ATOMIC_ACQUIRE);
        if(sampled[i]!=saved_sampled[i])batch[n++]=(record_t){now,46u+i,sampled[i]};
    }
    if(!n)return;
    bool fresh=!path[0];
    if(fresh){
        if(!sd_exists("GATEB") && sd_mkdir("GATEB")<0){last_retry=now;return;}
        unsigned i;
        for(i=0;i<1000;i++){
            snprintf(path,sizeof(path),"GATEB/OB2%03u.BIN",i);
            if(!sd_exists(path))break;
        }
        if(i==1000){path[0]=0;disabled=true;return;}
    }
    /* Existing files are never truncated. A failed append disables this trace. */
    int fd=sd_open(path,O_WRONLY|O_CREAT|O_APPEND);
    if(fd<0){if(fresh)path[0]=0;last_retry=now;return;}
    if(fresh){uint32_t header[]={0x54524247u,19u,12u};
        if(sd_write(fd,header,sizeof(header))!=(int)sizeof(header))disabled=true;}
    if(!disabled && sd_write(fd,batch,n*sizeof(batch[0]))!=(int)(n*sizeof(batch[0])))disabled=true;
    if(sd_close(fd)!=0)disabled=true;
    if(!disabled){
        for(unsigned i=0;i<2;i++){
            uint32_t t=__atomic_load_n(&queues[i].tail,__ATOMIC_RELAXED);
            __atomic_store_n(&queues[i].tail,t+consumed[i],__ATOMIC_RELEASE);
            saved_lost[i]=lost[i];
            saved_sampled[i]=sampled[i];
        }
        written+=n*sizeof(batch[0]);
    }
    if(written>=2u*1024u*1024u)disabled=true;
#endif
}
