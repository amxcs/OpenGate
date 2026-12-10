#pragma once
#include <stdbool.h>
#include <stdint.h>

#define OPENGATE_IRX_BASE_PAGE 59490u
#define OPENGATE_ELF_BASE_PAGE 60000u
#define OPENGATE_TRACE_DMA_START_PAGE 62000u
#define OPENGATE_TRACE_DMA_END_PAGE 62001u
#define OPENGATE_TRACE_TRAMP_START_PAGE 62010u
#define OPENGATE_TRACE_LINK_OK_PAGE 62011u
#define OPENGATE_TRACE_LINK_FAIL_PAGE 62012u
#define OPENGATE_TRACE_CREATE_OK_PAGE 62013u
#define OPENGATE_TRACE_CREATE_FAIL_PAGE 62014u
#define OPENGATE_TRACE_START_OK_PAGE 62015u
#define OPENGATE_TRACE_START_FAIL_PAGE 62016u
#define OPENGATE_TRACE_START_CONTEXT_PAGE 62020u
#define OPENGATE_TRACE_START_BAD_ID_PAGE 62021u
#define OPENGATE_TRACE_START_UNKNOWN_ID_PAGE 62022u
#define OPENGATE_TRACE_START_ACTIVE_PAGE 62023u
#define OPENGATE_TRACE_START_OTHER_PAGE 62024u
#define OPENGATE_TRACE_HEX_START_PAGE 62025u
#define OPENGATE_TRACE_HEX_END_PAGE 62040u

typedef enum {
    OPENGATE_DIAG_IDLE = 0,
    OPENGATE_DIAG_FILES_READY,
    OPENGATE_DIAG_IRX_MISSING,
    OPENGATE_DIAG_ELF_MISSING,
    OPENGATE_DIAG_IRX_READ,
    OPENGATE_DIAG_IRX_END,
    OPENGATE_DIAG_RESTORE_READ,
    OPENGATE_DIAG_RESTORE_END,
    OPENGATE_DIAG_DMA_START,
    OPENGATE_DIAG_DMA_END,
    OPENGATE_DIAG_TRAMP_START,
    OPENGATE_DIAG_LINK_OK,
    OPENGATE_DIAG_LINK_FAIL,
    OPENGATE_DIAG_CREATE_OK,
    OPENGATE_DIAG_CREATE_FAIL,
    OPENGATE_DIAG_START_OK,
    OPENGATE_DIAG_START_FAIL,
    OPENGATE_DIAG_START_CONTEXT,
    OPENGATE_DIAG_START_BAD_ID,
    OPENGATE_DIAG_START_UNKNOWN_ID,
    OPENGATE_DIAG_START_ACTIVE,
    OPENGATE_DIAG_START_OTHER,
    OPENGATE_DIAG_ELF_READ,
    OPENGATE_DIAG_ELF_END,
    OPENGATE_DIAG_CARD_RETURN,
    OPENGATE_DIAG_SD_ERROR
} opengate_diag_t;

void opengate_builtin_reset(void);
void opengate_builtin_mount(void);
int opengate_builtin_read(uint32_t page, void *out, bool raw);
int opengate_builtin_write(uint32_t page, const void *data);
bool opengate_builtin_has_irx(void);
uint32_t opengate_builtin_irx_pages(void);
bool opengate_builtin_has_elf(void);
uint32_t opengate_builtin_elf_pages(void);
opengate_diag_t opengate_builtin_diag(void);
void opengate_builtin_note_card_return(void);
/* True once (then cleared) after the last BOOT.ELF page was requested and no
 * builtin-card read followed for quiet_us. Core 0. */
bool opengate_builtin_take_elf_done(uint32_t quiet_us);
/* Diagnostics: the firmware reads one page ahead of every requested page, and
 * that read-ahead runs through opengate_builtin_read() too. Marking it lets
 * the trace reflect only what the console actually asked for. */
void opengate_builtin_readahead(bool active);
/* Renders the ordered list of trace pages the console requested, as
 * "OG:<codes>". Returns the length, or 0 when nothing was traced yet. */
unsigned opengate_builtin_trace_str(char *out, unsigned max);
bool opengate_builtin_is_trace_page(uint32_t page);
/* FW25: ordered log of console read commands (called from core 1). */
void opengate_builtin_note_request(uint32_t page);
void opengate_builtin_note_delivered(uint32_t page);
/* SD log BOOT/OGLOG.TXT. opengate_log_request() is called on core 1 for
 * every read command; opengate_log_task() runs on core 0 when idle. */
void opengate_log_request(uint32_t page, bool builtin);
void opengate_log_task(void);
void opengate_log_note(const char *what);
