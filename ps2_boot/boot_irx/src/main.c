/* OpenGate Standard PS2SDK IRX Boot Module (BIOS 2.20 + 2.30)
 *
 * Built with official PS2SDK toolchain.
 * Relocated, loaded and executed via Sony MODLOAD's LoadModuleBuffer / StartModule.
 */
#include <irx.h>
#include <loadcore.h>
#include <stdint.h>
#include "ee_handoff_size.h"

IRX_ID("OpenGate_Boot", 1, 1);

typedef struct {
    void *src;
    void *dest;
    int size;
    int attr;
} SifDmaTransfer_t;

typedef struct {
    uint32_t attr;
    uint32_t option;
    void *entry;
    uint32_t stacksize;
    uint32_t priority;
} iop_thread_param_t;

typedef int (*read_raw_page_t)(int port, int slot, uint32_t page, void *buf);
typedef int (*sif_set_dma_t)(SifDmaTransfer_t *, int);
typedef int (*sif_dma_stat_t)(int);
typedef int (*cpu_suspend_intr_t)(int *);
typedef int (*cpu_resume_intr_t)(int);
typedef void (*sif_set_reg_t)(uint32_t);
typedef uint32_t (*sif_get_reg_t)(void);
typedef uint32_t (*sif_send_cmd_t)(int, void *, int, void *, void *, int);
typedef int (*sif_remove_cmd_t)(uint32_t);
typedef void (*sif_add_cmd_t)(uint32_t, void *, void *);
typedef int (*create_thread_t)(iop_thread_param_t *);
typedef int (*start_thread_t)(int, uint32_t);
typedef int (*delete_thread_t)(int);

#include "universal_profile.h"
#define READ_RAW_PAGE ((read_raw_page_t)og_raw)
#define SIF_SET_DMA   ((sif_set_dma_t)0x00016FC8)
/* Resolved intrman import stubs used by the ROM SIFMAN itself. */
#define CPU_SUSPEND_INTR ((cpu_suspend_intr_t)0x000178E0)
#define CPU_RESUME_INTR ((cpu_resume_intr_t)0x000178E8)
#define SIF_DMA_STAT  ((sif_dma_stat_t)0x00017170)
#define SIF_GET_MSFLAG ((sif_get_reg_t)0x000176BC)
#define SIF_SET_MSFLAG ((sif_set_reg_t)0x000176DC)
#define SIF_SET_SMFLAG ((sif_set_reg_t)0x00017728)
#define SIF_SEND_CMD ((sif_send_cmd_t)0x00018310)
#define SIF_ADD_CMD ((sif_add_cmd_t)0x0001818C)
#define SIF_REMOVE_CMD ((sif_remove_cmd_t)0x000181E4)
#define CREATE_THREAD ((create_thread_t)0x0000B68C)
#define START_THREAD  ((start_thread_t)0x0000BA58)
#define DELETE_THREAD ((delete_thread_t)0x0000B840)

#define EE_SYS_HANDLER_TABLE 0x00411A40u
#define EE_PROBE_HANDLER_SLOT 16u
#define EE_HANDLER 0x01F00000u
#define EE_HANDOFF_SHIM 0x01EF0000u
#define EE_STACK_TOP 0x01FF0000u

#define EE_ELF_BASE_PAGE 60000u
#define EE_MAX_ELF_BYTES (8u * 1024u * 1024u)
#define EE_MIN_LOAD_ADDR 0x00100000u
#define EE_STAGE_MIN 0x01000000u
#define EE_LOAD_LIMIT EE_HANDOFF_SHIM
#define EE_PROBE_BEACON_BIT 0x20000000u
#define EE_PAYLOAD_BEACON_BIT 0x10000000u
#define EE_BEACON_MASK (EE_PROBE_BEACON_BIT | EE_PAYLOAD_BEACON_BIT | \
                        0x0000FFFFu)
#define EE_PROBE_CID 0x80000010u
#define EE_REBOOT_CID 0x80000003u

static __attribute__((noinline)) int dma_wait(int id);
static __attribute__((noinline)) void settle_short(void);
static __attribute__((noinline)) void status(uint32_t code);
static __attribute__((noinline)) void diag_watch(void *marker);

static __attribute__((noinline)) int dma_one(void *src, uint32_t dest, uint32_t size);
static __attribute__((noinline)) uint32_t *ee_handoff_code(void);
static __attribute__((noinline)) int load_elf(uint32_t *rel);
static __attribute__((noinline, unused)) int arm_early(void);

static inline __attribute__((always_inline)) uint32_t rd16(const uint8_t *p, uint32_t off) {
    return *(const uint16_t *)(p + off);
}

static inline __attribute__((always_inline)) uint32_t rd32(const uint8_t *p, uint32_t off) {
    return *(const uint32_t *)(p + off);
}

/* Captured only on failure; no card IO while DMA completion is pending. */
static int dma_last_stat;
static volatile uint32_t dma_failure[16]; /* reason, src, dest, bytes, id */
static __attribute__((noinline)) void report_dma_failure(void *marker) {
    if (!dma_failure[0]) return;
    READ_RAW_PAGE(0,0,59580u+dma_failure[0],marker);
    for (uint32_t field=0;field<15; ++field) {
        uint32_t value=dma_failure[field+1];
        for (uint32_t digit=0;digit<8; ++digit)
            READ_RAW_PAGE(0,0,(field<4 ? 58000u+field*128u : 52000u+(field-4u)*128u)+digit*16u+((value>>(digit*4))&15u),marker);
    }
}

static __attribute__((noinline)) int dma_one(void *src, uint32_t dest, uint32_t size) {
    SifDmaTransfer_t dmat[1] __attribute__((aligned(16)));
    dmat[0].src = src;
    dmat[0].dest = (void *)dest;
    dmat[0].size = (int)size;
    dmat[0].attr = 0;
    int id = 0;
    for (uint32_t n = 0; id == 0 && n < 200000u; ++n) {
        int state;
        CPU_SUSPEND_INTR(&state);
        id = SIF_SET_DMA(dmat, 1);
        CPU_RESUME_INTR(state);
    }
    int result = dma_wait(id);
    if (result < 0) {
        dma_failure[0] = id < 0 ? 1u : (id == 0 ? 2u : 3u);
        dma_failure[1] = (uint32_t)src;
        dma_failure[2] = dest;
        dma_failure[3] = size;
        dma_failure[4] = (uint32_t)id;
        dma_failure[5] = (uint32_t)dma_last_stat;
        dma_failure[6] = *(volatile uint32_t *)0xBF801520u;
        dma_failure[7] = *(volatile uint32_t *)0xBF801524u;
        dma_failure[8] = *(volatile uint32_t *)0xBF801528u;
        dma_failure[9] = *(volatile uint32_t *)0xBF80152Cu;
        dma_failure[10] = *(volatile uint32_t *)0xBF801570u;
        dma_failure[11] = *(volatile uint32_t *)0xBF801574u;
        dma_failure[12] = *(volatile uint32_t *)0xBD000040u;
        /* These data addresses are from the same ROM SIFMAN image as the APIs. */
        dma_failure[13] = *(volatile uint16_t *)0x000179B0u;
        dma_failure[14] = *(volatile uint32_t *)0x000179B4u;
        dma_failure[15] = *(volatile uint32_t *)0x000179B8u;
    }
    return result;
}

#include "mmce_reader.h"

static __attribute__((noinline)) int read_elf_page(uint32_t page, uint8_t *buf) {
    if (mmce_active) return mmce_read_page(page,buf);
    return READ_RAW_PAGE(0, 0, EE_ELF_BASE_PAGE + page, buf);
}

static __attribute__((noinline)) int load_elf(uint32_t *rel) {
    uint8_t page_buf[512] __attribute__((aligned(16)));
    uint8_t packed[512] __attribute__((aligned(16)));
    if (read_elf_page(0, page_buf) < 0)
        return -4;

    if (page_buf[0] != 0x7F || page_buf[1] != 'E' ||
        page_buf[2] != 'L' || page_buf[3] != 'F' ||
        page_buf[4] != 1 || page_buf[5] != 1 || page_buf[6] != 1 ||
        rd16(page_buf, 16) != 2 || rd16(page_buf, 18) != 8 ||
        rd32(page_buf, 20) != 1 || rd16(page_buf, 40) != 52)
        return -1;

    uint32_t entry = rd32(page_buf, 24);
    uint32_t phoff = rd32(page_buf, 28);
    uint32_t phentsize = rd16(page_buf, 42);
    uint32_t phnum = rd16(page_buf, 44);
    const uint32_t file_limit = (131072u - EE_ELF_BASE_PAGE) * 512u;
    if (phentsize != 32u || phnum == 0 || phnum > 8u ||
        phoff < 52u || (phoff & 3u) != 0 ||
        phoff > file_limit || phnum * 32u > file_limit - phoff)
        return -1;
    if (mmce_active && (phoff>mmce_length || phnum*32u>mmce_length-phoff)) return -1;

    struct segment { uint32_t offset, addr, filesz, memsz; };
    /* Scalar volatile accesses avoid a libc memcpy dependency in this IRX. */
    volatile struct segment segments[8];
    uint32_t load_count = 0, entry_found = 0, needs_stage = 0;
    uint32_t last_page = 0;
    if ((entry & 3u) != 0)
        return -1;
    for (uint32_t i = 0; i < phnum; ++i) {
        /* Preserve the whole header before a raw read can overwrite page_buf.
         * Each aligned word fits a page even when the 32-byte header straddles. */
        uint32_t header[8];
        for (uint32_t word = 0; word < 8u; ++word) {
            uint32_t pos = phoff + i * 32u + word * 4u;
            uint32_t page = pos / 512u;
            if (page != last_page && read_elf_page(page, page_buf) < 0)
                return -3;
            last_page = page;
            header[word] = rd32(page_buf, pos & 511u);
        }
        if (header[0] != 1u)
            continue;
        struct segment s = { header[1], header[2], header[4], header[5] };
        /* Validate every load before any DMA, including the last header. */
        if (s.memsz == 0 || s.memsz < s.filesz ||
            s.addr < EE_MIN_LOAD_ADDR || s.addr >= EE_LOAD_LIMIT ||
            s.memsz > EE_LOAD_LIMIT - s.addr ||
            s.offset > file_limit || s.filesz > file_limit - s.offset)
            return -1;
        if (mmce_active && (s.offset>mmce_length || s.filesz>mmce_length-s.offset)) return -1;
        if (entry >= s.addr && entry - s.addr < s.filesz)
            entry_found = 1;
        needs_stage |= (s.addr & 15u) || s.addr < EE_STAGE_MIN;
        /* Keep a private, address-ordered plan: raw reads overwrite page_buf. */
        uint32_t j = load_count;
        while (j != 0 && segments[j - 1u].addr > s.addr) {
            segments[j].offset = segments[j - 1u].offset;
            segments[j].addr = segments[j - 1u].addr;
            segments[j].filesz = segments[j - 1u].filesz;
            segments[j].memsz = segments[j - 1u].memsz;
            --j;
        }
        segments[j].offset = s.offset;
        segments[j].addr = s.addr;
        segments[j].filesz = s.filesz;
        segments[j].memsz = s.memsz;
        ++load_count;
    }

    if (load_count == 0 || !entry_found)
        return -1;
    for (uint32_t i = 1; i < load_count; ++i)
        if (segments[i].addr < segments[i - 1u].addr + segments[i - 1u].memsz)
            return -1;

    /* Release ABI: original four words, exact final tail address/count,
     * sixteen tail bytes, source image end, then final copy destination
     * (zero for the existing direct path; 48 bytes total).
     * The EE writes these bytes; IOP DMA stays inside the aligned prefix. */
    for (uint32_t i = 4; i < 12; ++i)
        rel[i] = 0;
    uint32_t memory_end = segments[load_count - 1u].addr + segments[load_count - 1u].memsz;
    if (needs_stage) {
        uint32_t base = segments[0].addr;
        uint32_t span = memory_end - base;
        uint32_t staging = EE_STAGE_MIN;
        /* Reserve a contiguous source disjoint from the entire destination span. */
        if (span > EE_LOAD_LIMIT - EE_STAGE_MIN)
            return -1;
        if (staging < memory_end && base < staging + span) {
            staging = (memory_end + 15u) & ~15u;
            if (span > EE_LOAD_LIMIT - staging)
                return -1;
        }
        rel[10] = staging + span;
        rel[11] = base;
        if (rel[10] & 15u) {
            rel[4] = rel[10] & ~15u;
            rel[5] = rel[10] & 15u;
        }
        for (uint32_t done = 0; done < span;) {
            uint32_t n = span - done;
            if (n > sizeof(packed))
                n = sizeof(packed);
            uint32_t transfer = (n + 15u) & ~15u;
            for (uint32_t i = 0; i < transfer; ++i)
                packed[i] = 0;
            uint32_t start = base + done;
            for (uint32_t s = 0; s < load_count; ++s) {
                uint32_t first = segments[s].addr;
                uint32_t last = first + segments[s].filesz;
                if (first < start)
                    first = start;
                if (last > start + n)
                    last = start + n;
                while (first < last) {
                    uint32_t pos = segments[s].offset + first - segments[s].addr;
                    uint32_t page = pos / 512u;
                    uint32_t at = pos & 511u;
                    if (page != last_page && read_elf_page(page, page_buf) < 0)
                        return -3;
                    last_page = page;
                    uint32_t count = 512u - at;
                    if (count > last - first)
                        count = last - first;
                    for (uint32_t i = 0; i < count; ++i)
                        packed[first - start + i] = page_buf[at + i];
                    first += count;
                }
            }
            for (uint32_t i = 0; i < transfer; i += 4u)
                rel[1] += *(const uint32_t *)(packed + i);
            uint32_t dma_size = n & ~15u;
            if (dma_size < n) {
                uint8_t *tail = (uint8_t *)(rel + 6);
                for (uint32_t i = dma_size; i < n; ++i)
                    tail[i - dma_size] = packed[i];
            }
            if (dma_size && dma_one(packed, staging + done, dma_size) < 0)
                return -2;
            done += n;
        }
        rel[0] = entry;
        rel[2] = staging;
        rel[3] = span;
        return 0;
    }
    rel[10] = memory_end;
    if (memory_end & 15u) {
        rel[4] = memory_end & ~15u;
        rel[5] = memory_end & 15u;
    }

    for (uint32_t segment = 0; segment < load_count; ++segment) {
        uint32_t p_offset = segments[segment].offset;
        uint32_t p_vaddr = segments[segment].addr;
        uint32_t p_filesz = segments[segment].filesz;
        uint32_t rounded_filesz = (p_filesz + 15u) & ~15u;
        uint32_t zero_end = segment + 1u < load_count ? segments[segment + 1u].addr :
                           p_vaddr + segments[segment].memsz;
        uint32_t done = 0;
        while (done < p_filesz) {
            uint32_t file_pos = p_offset + done;
            uint32_t chunk = p_filesz - done;
            uint8_t *data;
            if ((p_offset & 15u) == 0) {
                /* Preserve the aligned direct-DMA path and its read sequence. */
                uint32_t page_index = file_pos / 512u;
                uint32_t in_page = file_pos & 511u;
                if ((page_index != last_page || done != 0) &&
                    read_elf_page(page_index, page_buf) < 0)
                    return -3;
                last_page = page_index;
                if (chunk > 512u - in_page)
                    chunk = 512u - in_page;
                data = page_buf + in_page;
            } else {
                /* Gather complete aligned transfers across raw-page boundaries.
                 * Only previously unsupported offsets use this extra copy. */
                if (chunk > sizeof(packed))
                    chunk = sizeof(packed);
                for (uint32_t copied = 0; copied < chunk;) {
                    uint32_t pos = file_pos + copied;
                    uint32_t page_index = pos / 512u;
                    uint32_t in_page = pos & 511u;
                    if (page_index != last_page && read_elf_page(page_index, page_buf) < 0)
                        return -3;
                    last_page = page_index;
                    uint32_t n = 512u - in_page;
                    if (n > chunk - copied)
                        n = chunk - copied;
                    for (uint32_t i = 0; i < n; ++i)
                        packed[copied + i] = page_buf[in_page + i];
                    copied += n;
                }
                data = packed;
            }
            uint32_t transfer = (chunk + 15u) & ~15u;
            if ((p_vaddr + done) & 15u)
                return -1;
            /* Both possible sources remain owned until dma_one completes. */
            for (uint32_t i = chunk; i < transfer; ++i)
                data[i] = 0;
            for (uint32_t i = 0; i < transfer; i += 4u)
                rel[1] += *(const uint32_t *)(data + i);
            uint32_t dma_size = (zero_end - p_vaddr - done) & ~15u;
            if (dma_size > transfer)
                dma_size = transfer;
            if (dma_size < chunk) {
                uint8_t *tail = (uint8_t *)(rel + 6);
                for (uint32_t i = dma_size; i < chunk; ++i)
                    tail[i - dma_size] = data[i];
            }
            if (dma_size && dma_one(data, p_vaddr + done, dma_size) < 0)
                return -2;
            done += chunk;
        }

        for (uint32_t i = 0; i < sizeof(page_buf); ++i)
            page_buf[i] = 0;
        uint32_t bss_addr = p_vaddr + rounded_filesz;
        uint32_t prefix_end = zero_end & ~15u;
        if (bss_addr > prefix_end)
            bss_addr = prefix_end;
        /* Zero BSS and inter-segment gaps so one contiguous checksum is valid. */
        uint32_t bss_left = prefix_end - bss_addr;
        while (bss_left != 0) {
            uint32_t n = bss_left > sizeof(page_buf) ? sizeof(page_buf) : bss_left;
            if (dma_one(page_buf, bss_addr, n) < 0)
                return -2;
            bss_addr += n;
            bss_left -= n;
        }
        last_page = 0xffffffffu; /* page_buf was reused as the zero source. */
    }
    rel[0] = entry;
    rel[2] = segments[0].addr;
    /* Preserve the exact release range for existing single-segment ELFs. */
    rel[3] = load_count == 1 ? (segments[0].filesz + 15u) & ~15u :
             segments[load_count - 1u].addr + segments[load_count - 1u].memsz - rel[2];
    if (load_count == 1 && rel[3] > segments[0].memsz)
        rel[3] = segments[0].memsz;
    return 0;
}

static __attribute__((noinline)) int arm_early(void) {
    uint32_t *shim = ee_handoff_code();
    uint32_t hooks[8] __attribute__((aligned(16)));
    volatile uint32_t *hook_words = hooks;
    for (uint32_t i = 0; i < 8; i += 2) {
        hook_words[i] = 0x087BC000u; /* j 0x01EF0000 */
        hook_words[i + 1] = 0;
    }

    uint32_t args[48] __attribute__((aligned(16)));
    volatile uint32_t *words = args;
    for (uint32_t i = 0; i < 48; ++i) words[i] = 0;
    args[33] = 1;
    args[34] = 0x01F00190u;
    args[36] = 0x3A30636Du;
    args[37] = 0x4F4F422Fu;
    args[38] = 0x4F422F54u;
    args[39] = 0x452E544Fu;
    args[40] = 0x0000464Cu;
    uint32_t hook1 = 0x0025E8F0u;
    uint32_t hook2 = 0x0026FFD0u;
    const volatile char *romver = (const volatile char *)0xBFC7FF00u;
    if (romver[0] == '0' && romver[1] == '2' && romver[2] == '2') {
        /* BIOS 2.20 (SCPH-77004 etc.): OSDSYS hooks are shifted by +0x800 */
        hook1 = 0x0025F0F0u;
        hook2 = 0x002707D0u;
    }

    SifDmaTransfer_t dmat[4] __attribute__((aligned(16)));
    dmat[0].src = shim;
    dmat[0].dest = (void *)EE_HANDOFF_SHIM;
    dmat[0].size = EE_SHIM_BYTES;
    dmat[0].attr = 0;
    dmat[1].src = args;
    dmat[1].dest = (void *)0x01F00100u;
    dmat[1].size = sizeof(args);
    dmat[1].attr = 0;
    dmat[2].src = hooks;
    dmat[2].dest = (void *)hook1;
    dmat[2].size = sizeof(hooks);
    dmat[2].attr = 0;
    dmat[3].src = hooks;
    dmat[3].dest = (void *)hook2;
    dmat[3].size = sizeof(hooks);
    dmat[3].attr = 0;
    SIF_SET_MSFLAG(EE_BEACON_MASK);
    return dma_wait(SIF_SET_DMA(dmat, 4));
}

static __attribute__((noinline)) int dma_wait(int id) {
    if (id <= 0) {
        dma_last_stat = (int)0x80000000u;
        return -1;
    }
    int last = 0;
    for (uint32_t i = 0; i < 4000000u; ++i) {
        last = SIF_DMA_STAT(id);
        if (last < 0)
            return 0;
    }
    dma_last_stat = last;
    return -1;
}

#ifndef SETTLE_ITERS
#define SETTLE_ITERS 278528u /* 85 ms at ~3277 iterations/ms */
#endif
static __attribute__((noinline)) void settle_short(void) {
    for (volatile uint32_t i = 0; i < SETTLE_ITERS; ++i) { }
}

static __attribute__((noinline)) void status(uint32_t code) {
#ifdef DIAG_MARKERS
    uint8_t buf[512] __attribute__((aligned(16)));
    READ_RAW_PAGE(0, 0, 61900u + code, buf);
#else
    (void)code;
#endif
}

/* Diagnostic only. Read markers are outside the ELF channel, including after
 * card return (the firmware logs MC READ too). No marker data is consumed. */
static __attribute__((noinline)) void diag_watch(void *marker) {
    uint32_t last = 0xFFFFFFFFu;
    uint32_t exec_digit = 0;
    uint32_t early_last = 0xFFFFFFFFu;
    uint32_t opl_armed = 0, opl_return_digit = 0;
    read_elf_page(59720u-EE_ELF_BASE_PAGE,marker);
    for (uint32_t n = 4000000u; n; --n) {
        uint32_t flags = SIF_GET_MSFLAG();
        if (opl_armed && (flags & 0x04000000u)) {
            uint32_t phase=(flags>>8)&15u;
            uint32_t page=58500u+phase;
            if (phase==8u) {
                if (opl_return_digit>=8u) return;
                page=58000u+opl_return_digit*16u+((flags>>20)&15u);
                ++opl_return_digit;
            }
            if (read_elf_page(page-EE_ELF_BASE_PAGE,marker)<0) return;
            /* Preserve bit16 SIFINIT; event payload uses bits23:20. */
            SIF_SET_MSFLAG(0x04f00f00u);
            SIF_SET_SMFLAG(0x2000u);
            if (phase==7u) return; /* Actual unpacked entry ACKed. */
            continue;
        }
        if (flags & 0x80000000u) {
            if (read_elf_page(59723u-EE_ELF_BASE_PAGE,marker) < 0)
                return;
            SIF_SET_MSFLAG(0x80000000u);
            SIF_SET_SMFLAG(0x1000u);
            exec_digit = 0;
            continue;
        }
        if (flags & 0x40000000u) {
            if (exec_digit >= 64u || read_elf_page(56000u-EE_ELF_BASE_PAGE+exec_digit*16u+((flags>>16)&15u),marker) < 0)
                return;
            SIF_SET_MSFLAG(0x400F0000u);
            SIF_SET_SMFLAG(0x2000u);
            ++exec_digit;
            continue;
        }
        if (flags & 0x20u) {
            uint32_t reason=(flags>>16)&7u;
            if (read_elf_page(59880u-EE_ELF_BASE_PAGE+reason,marker)<0) return;
            if (reason==7u && !opl_armed) {
                /* The original pre-payload marker now arms the OPL observer.
                 * Preserve SIFINIT while clearing old stage/event/error bits. */
                if (read_elf_page(58500u-EE_ELF_BASE_PAGE,marker)<0) return;
                SIF_SET_MSFLAG(0x0ff60f20u);
                opl_armed=1;
                SIF_SET_SMFLAG(0x400u);
                /* x62 build_final_ack.py patches the equivalent x61 branch
                 * to return, retaining the complete compiled x61 layout. */
                return;
            }
            return;
        }
        if (flags & 0x4000u) {
            if (read_elf_page(59721u-EE_ELF_BASE_PAGE,marker) >= 0) {
                SIF_SET_MSFLAG(0x4000u);
                SIF_SET_SMFLAG(0x4000u);
            }
            continue;
        }
        uint32_t early = (flags >> 20) & 0xFFu;
        if (early != early_last) {
            read_elf_page(58700u-EE_ELF_BASE_PAGE+early,marker);
            early_last = early;
        }
        uint32_t phase = (flags >> 8) & 0x1Fu;
        if (phase != last) {
            read_elf_page(59600u-EE_ELF_BASE_PAGE+phase,marker);
            last = phase;
        }
    }
    read_elf_page(59722u-EE_ELF_BASE_PAGE,marker);
}

static __attribute__((noinline)) void thread_word(uint32_t field, uint32_t value, void *buf) {
    for (uint32_t digit=0;digit<8u;++digit)
        READ_RAW_PAGE(0,0,51000u+field*128u+digit*16u+((value>>(digit*4u))&15u),buf);
}

#include "ready_timing.h"

/* Worker thread running at priority 126 */
static void boot_worker(void) {
    uint32_t release[128] __attribute__((aligned(16)));
    uint8_t marker[512] __attribute__((aligned(16)));
    volatile uint32_t *release_words = release;
    for (uint32_t i = 0; i < 12; ++i)
        release_words[i] = 0;

    /* Sample the same ROM system clock without issuing card I/O. */
    uint32_t ready_stats[4];
    ready_stats[0] = ready_clock();
    /* Keep x52 settle and maximum 24 additional waits unchanged. */
    settle_short();
    ready_stats[1] = ready_clock();

    uint32_t pre = 0;
    while (pre < 24u && !(SIF_GET_MSFLAG() & EE_PAYLOAD_BEACON_BIT)) {
        settle_short();
        ++pre;
    }

    /* A timeout is not permission to overwrite EE memory. */
    uint32_t beacon=SIF_GET_MSFLAG();
    if (!(beacon & EE_PAYLOAD_BEACON_BIT)) {
        READ_RAW_PAGE(0,0,59319u,marker);
        return;
    }
    ready_stats[2] = ready_clock();
    ready_stats[3] = pre;
    if (ready_diagnostic(marker, ready_stats) < 0) return;
    READ_RAW_PAGE(0,0,59318u,marker);

    /* Stream BOOT.ELF */
    READ_RAW_PAGE(0,0,59550u,marker); /* before ELF load */
    READ_RAW_PAGE(0,0,59555u,marker); /* MMCE open requested */
    int mmce_result = mmce_open();
    int use_mmce = mmce_result==0;
    READ_RAW_PAGE(0,0,use_mmce ? 59556u : (mmce_result==-2 ? 59559u : 59557u),marker);
    if (mmce_result<0) mmce_report_open_failure(marker);
    int loaded = mmce_result==-2 ? -3 : load_elf(release);
    if (use_mmce) {
        if (mmce_finish(loaded)<0 && loaded>=0) loaded=-3;
        READ_RAW_PAGE(0,0,59558u,marker); /* MMCE closed */
    }
    READ_RAW_PAGE(0,0,59551u,marker); /* load_elf returned */
    if (loaded < 0) {
        READ_RAW_PAGE(0,0,59570u+(uint32_t)-loaded,marker);
        report_dma_failure(marker);
        status((uint32_t)-loaded);
        return;
    }
    if (dma_one(release, 0x01F001C0u, 48) < 0) {
        READ_RAW_PAGE(0,0,59569u,marker);
        report_dma_failure(marker);
        return;
    }
    READ_RAW_PAGE(0,0,59552u,marker); /* release DMA completed */

    SIF_ADD_CMD(EE_REBOOT_CID, (void *)0x0001B3F8u, (void *)0x0001B720u);
    READ_RAW_PAGE(0,0,59553u,marker); /* command registration returned */
    SIF_SET_SMFLAG(0x00008000u); /* EE enters the loaded ELF */
    READ_RAW_PAGE(0,0,59554u,marker); /* EE release register call returned */
    diag_watch(release); /* release DMA completed; reuse its 512-byte backing. */
}

void * volatile g_shim __attribute__((used)) = (void *)ee_handoff_code;

/* Module Entry Point called by StartModule */
int _start(int argc, char *argv[]) {
    (void)argc;
    (void)argv;
    if (!og_init_profile()) return MODULE_NO_RESIDENT_END;
    uint8_t trace[512] __attribute__((aligned(16)));
    READ_RAW_PAGE(0,0,59310u,trace);

    /* MCMAN has not returned to EE yet: discard early trace bits from prior RESET. */
    SIF_SET_MSFLAG(0x8FF00000u);

    /* 2. Create the background worker to stream BOOT.ELF after MCMAN yields */
    iop_thread_param_t th;
    th.attr = 0x02000000u; /* TH_C */
    th.option = 0;
    th.entry = (void *)boot_worker;
    th.stacksize = 8192;
    th.priority = 126; /* Must be 126 (lowest user) so MCMAN (~70) can return to EE first! */

    READ_RAW_PAGE(0,0,59311u,trace);
    int thid = CREATE_THREAD(&th);
    READ_RAW_PAGE(0,0,59312u,trace);
    thread_word(2,(uint32_t)thid,trace);
    if (thid <= 0) {
        READ_RAW_PAGE(0,0,59315u,trace);
        return MODULE_NO_RESIDENT_END;
    }
    int started=START_THREAD(thid, 0);
    READ_RAW_PAGE(0,0,59313u,trace);
    thread_word(3,(uint32_t)started,trace);
    if (started < 0) {
        READ_RAW_PAGE(0,0,59316u,trace);
        /* A failed start leaves a dormant thread referring to this module.
         * Unload only after deletion; otherwise keep its entry code alive. */
        if (DELETE_THREAD(thid) < 0)
            return MODULE_RESIDENT_END;
        return MODULE_NO_RESIDENT_END;
    }
    READ_RAW_PAGE(0,0,59314u,trace);
    return MODULE_RESIDENT_END;
}

static __attribute__((noinline)) uint32_t *ee_handoff_code(void) {
    uint32_t *code;
    __asm__ volatile (
        ".set push\n.set noreorder\n"
        "bal 1f\n"
        "nop\n"
        "0: .balign 16\n"
        "2:\n"
#include "ee_handoff_words.inc"
        "1: addiu %0,$ra,2b-0b\n"
        ".set pop\n"
        : "=r" (code) : : "ra");
    return code;
}
