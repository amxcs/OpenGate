#pragma once
#include <stdint.h>
#include <stdbool.h>

/* A long-idle 0x11 is provisional: PS2BBL also sends it before 0x28.
 * G3 can retry 0x11 once before F3 (OB2075: 302us, then 1478us).
 * Keep the single-probe 1ms window; allow at most one retry and a total
 * 2ms deadline from the original probe. Any other command cancels it. */
typedef struct {
    uint32_t wire_us, wire_gap, probe_us, probe_gap;
    bool card_wire, awaiting, retried;
} opengate_reset220_t;
enum { OG220_NONE, OG220_PROBE, OG220_REJECT, OG220_MATCH, OG220_REPEAT };

static inline void opengate_reset220_wire(opengate_reset220_t *s,
                                          uint32_t command,uint32_t now,uint32_t gap) {
    uint32_t deadline=s->retried?2000u:1000u;
    if(command!=0x81 || now-s->probe_us>deadline)s->awaiting=false;
    s->wire_us=now;s->wire_gap=gap;s->card_wire=command==0x81;
}

static inline unsigned opengate_reset220_command(opengate_reset220_t *s,
                                                uint32_t command,uint32_t now) {
    uint32_t elapsed=now-s->probe_us;
    uint32_t deadline=s->retried?2000u:1000u;
    bool confirm=s->awaiting && s->card_wire && command==0xf3 &&
                 elapsed<=deadline;
    if(s->awaiting && s->card_wire && command==0x11 && !s->retried &&
       elapsed<=1000u){
        s->retried=true;
        return OG220_REPEAT;
    }
    bool was_awaiting=s->awaiting;
    s->awaiting=false;
    if(confirm)return OG220_MATCH;
    if(s->card_wire && command==0x11 && s->wire_gap>=1400000u &&
       now-s->wire_us<=1000u){
        s->probe_us=now;s->probe_gap=s->wire_gap;s->awaiting=true;s->retried=false;
        return OG220_PROBE;
    }
    return was_awaiting?OG220_REJECT:OG220_NONE;
}

/* These handlers touch auth/terminator state only, not page buffers or size. */
static inline bool opengate_reset220_auth_command(uint32_t command) {
    return command==0x11 || command==0x12 || command==0x27 || command==0x28 ||
           command==0xf0 || command==0xf1 || command==0xf2 || command==0xf3 ||
           command==0xf7;
}
