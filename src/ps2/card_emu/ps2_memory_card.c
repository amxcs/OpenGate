#include "reset_bin_trace.h"
#include "opengate_reset220.h"
#include "history_tracker/ps2_history_tracker.h"
#include "ps2_cardman.h"
#include "debug.h"
#include "hardware/timer.h"
#include "keystore.h"
#include "pico/multicore.h"
#include "pico/platform.h"
#include "ps2_mc_auth.h"
#include "ps2_mc_commands.h"
#include "ps2_mc_internal.h"
#include "mmceman/ps2_mmceman.h"
#include "mmceman/ps2_mmceman_commands.h"
#include "mmceman/ps2_mmceman_fs.h"
#include "ps2_card_backend.h"
#include "ps2_mc_data_interface.h"

#include <hardware/watchdog.h>
#include <settings.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#if LOG_LEVEL_PS2_MC == 0
#define log(x...)
#else
#define log(level, fmt, x...) LOG_PRINT(LOG_LEVEL_PS2_MC, level, fmt, ##x)
#endif



uint8_t term = 0xFF;

static int memcard_running;
volatile bool ps2_card_active;

/* OpenGate real-reset detection. Transactions are grouped into clusters separated
 * by >= 100 ms (start to start). A console boot probes the bus with a burst of
 * ~22 transactions starting with 0x21; a real reset has >= 1.4 s of silence
 * before that burst, the console's own IOP reboots ~1.0 s or less. The re-arm
 * is requested the moment the burst reaches OPENGATE_BOOT_BURST_MIN (~1.1 s
 * before the console's 0xF3 auth reset), so the card switch is finished before
 * MagicGate auth begins. */
static uint32_t gb_last_start, gb_cl_pregap, gb_cl_n21;
#ifdef OPENGATE_BIOS220_AUTH_RESET
static opengate_reset220_t gb_reset220;
#endif
static inline void __time_critical_func(opengate_reset_track)(uint8_t cmd) {
    uint32_t now = time_us_32();
    uint32_t gap = gb_last_start ? now - gb_last_start : 0u;
    bool first = !gb_last_start;
    reset_bin_wire(cmd,now,gap);
#ifdef OPENGATE_BIOS220_AUTH_RESET
    opengate_reset220_wire(&gb_reset220,cmd,now,gap);
#endif
    gb_last_start = now;
    if (first || gap >= 100000u) {
        gb_cl_pregap = gap;
        gb_cl_n21 = 0;
    }
    if (cmd == 0x21) {
        uint32_t count=++gb_cl_n21;
        reset_bin_record(24,count);
        if(count==OPENGATE_BOOT_BURST_MIN) {
            bool real=gb_cl_pregap>=OPENGATE_RESET_PREGAP_US;
            reset_bin_record(29,(real?0x80000000u:0u)|(gb_cl_pregap&0x3fffffffu));
            if(real)ps2_cardman_opengate_notify_reset();
        }
    }
}

volatile int ps2_mc_exit_request;
static volatile int mc_exit_response, mc_enter_request, mc_enter_response;

static int memcard_variant;
static bool backend_mode;

ps2_memory_card_backend_t* ps2_card_backend = NULL;

#ifdef OPENGATE_BIOS220_AUTH_RESET
static void __attribute__((noinline)) __time_critical_func(opengate_auth_reset_track)(uint8_t cmd) {
    unsigned decision=opengate_reset220_command(&gb_reset220,cmd,time_us_32());
    if(decision==OG220_PROBE)reset_bin_record(48,gb_reset220.probe_gap);
    else if(decision==OG220_REPEAT)reset_bin_record(52,time_us_32()-gb_reset220.probe_us);
    else if(decision==OG220_REJECT)reset_bin_record(49,cmd);
    else if(decision==OG220_MATCH){
        reset_bin_record(49,0x80000000u|cmd);
        ps2_cardman_opengate_notify_auth_reset();
    }
}

static bool __time_critical_func(opengate_auth_media_ready)(void) {
    if(!ps2_cardman_opengate_auth_pending())return true;
    uint32_t start=time_us_32();
    reset_bin_record(51,1);
    while(ps2_cardman_opengate_auth_pending()){
        /* Abort only this media transaction if its host has gone away.
         * Auth commands never enter this wait. Mounting remains Core0's job. */
        if(ps2_card_backend->transactionAborted() || ps2_mc_exit_request ||
           time_us_32()-start>=10000u){
            reset_bin_record(51,3);return false;
        }
    }
    reset_bin_record(51,2);return true;
}
#endif

const uint8_t EccTable[] = {
    0x00, 0x87, 0x96, 0x11, 0xa5, 0x22, 0x33, 0xb4, 0xb4, 0x33, 0x22, 0xa5, 0x11, 0x96, 0x87, 0x00, 0xc3, 0x44, 0x55, 0xd2, 0x66, 0xe1, 0xf0, 0x77, 0x77, 0xf0,
    0xe1, 0x66, 0xd2, 0x55, 0x44, 0xc3, 0xd2, 0x55, 0x44, 0xc3, 0x77, 0xf0, 0xe1, 0x66, 0x66, 0xe1, 0xf0, 0x77, 0xc3, 0x44, 0x55, 0xd2, 0x11, 0x96, 0x87, 0x00,
    0xb4, 0x33, 0x22, 0xa5, 0xa5, 0x22, 0x33, 0xb4, 0x00, 0x87, 0x96, 0x11, 0xe1, 0x66, 0x77, 0xf0, 0x44, 0xc3, 0xd2, 0x55, 0x55, 0xd2, 0xc3, 0x44, 0xf0, 0x77,
    0x66, 0xe1, 0x22, 0xa5, 0xb4, 0x33, 0x87, 0x00, 0x11, 0x96, 0x96, 0x11, 0x00, 0x87, 0x33, 0xb4, 0xa5, 0x22, 0x33, 0xb4, 0xa5, 0x22, 0x96, 0x11, 0x00, 0x87,
    0x87, 0x00, 0x11, 0x96, 0x22, 0xa5, 0xb4, 0x33, 0xf0, 0x77, 0x66, 0xe1, 0x55, 0xd2, 0xc3, 0x44, 0x44, 0xc3, 0xd2, 0x55, 0xe1, 0x66, 0x77, 0xf0, 0xf0, 0x77,
    0x66, 0xe1, 0x55, 0xd2, 0xc3, 0x44, 0x44, 0xc3, 0xd2, 0x55, 0xe1, 0x66, 0x77, 0xf0, 0x33, 0xb4, 0xa5, 0x22, 0x96, 0x11, 0x00, 0x87, 0x87, 0x00, 0x11, 0x96,
    0x22, 0xa5, 0xb4, 0x33, 0x22, 0xa5, 0xb4, 0x33, 0x87, 0x00, 0x11, 0x96, 0x96, 0x11, 0x00, 0x87, 0x33, 0xb4, 0xa5, 0x22, 0xe1, 0x66, 0x77, 0xf0, 0x44, 0xc3,
    0xd2, 0x55, 0x55, 0xd2, 0xc3, 0x44, 0xf0, 0x77, 0x66, 0xe1, 0x11, 0x96, 0x87, 0x00, 0xb4, 0x33, 0x22, 0xa5, 0xa5, 0x22, 0x33, 0xb4, 0x00, 0x87, 0x96, 0x11,
    0xd2, 0x55, 0x44, 0xc3, 0x77, 0xf0, 0xe1, 0x66, 0x66, 0xe1, 0xf0, 0x77, 0xc3, 0x44, 0x55, 0xd2, 0xc3, 0x44, 0x55, 0xd2, 0x66, 0xe1, 0xf0, 0x77, 0x77, 0xf0,
    0xe1, 0x66, 0xd2, 0x55, 0x44, 0xc3, 0x00, 0x87, 0x96, 0x11, 0xa5, 0x22, 0x33, 0xb4, 0xb4, 0x33, 0x22, 0xa5, 0x11, 0x96, 0x87, 0x00};

void calcECC(uint8_t *ecc, const uint8_t *data) {
    int i, c;

    ecc[0] = ecc[1] = ecc[2] = 0;

    for (i = 0; i < 0x80; i++) {
        c = EccTable[data[i]];

        ecc[0] ^= c;
        if (c & 0x80) {
            ecc[1] ^= ~i;
            ecc[2] ^= i;
        }
    }
    ecc[0] = ~ecc[0];
    ecc[0] &= 0x77;

    ecc[1] = ~ecc[1];
    ecc[1] &= 0x7f;

    ecc[2] = ~ecc[2];
    ecc[2] &= 0x7f;

    return;
}

static void __time_critical_func(mc_main_loop)(void) {
    while (1) {
        uint8_t cmd = 0;

        while (!ps2_card_backend->transactionAborted()) {
            if (ps2_mc_exit_request) {
                return;
            }
        }

        if (mmceman_timeout_detected) {
            log(LOG_WARN, "Timeout detected during MMCEMAN OP, PS2 likely reset\n");
            mmceman_callback = NULL;
            mmceman_transfer_stage = 0;

            //Only set if we're in a read
            if (ps2_mmceman_fs_get_operation() == 0x3) {
                mmceman_fs_abort_read = true;
            }
            mmceman_timeout_detected = false;
        }

        ps2_card_backend->signalTransactionReady();
        if (mmceman_callback != NULL) {
            mmceman_callback();
            continue;
        }

        uint8_t received = ps2_card_backend->receiveFirst(&cmd);

        if (received == PS2_RECEIVE_EXIT) {
            break;
        }
        if (received == PS2_RECEIVE_RESET)
            continue;


        opengate_reset_track(cmd);
        if (cmd == PS2_SIO2_CMD_IDENTIFIER) {
            if (ps2_card_backend->probe()) {
                continue;
            }

            //Don't respond to mcman after a card switch to trigger its internal reset
            if (mmceman_mcman_retry_counter > 0) {
                log(LOG_WARN, "Ignoring mcman for another %i requests\n", mmceman_mcman_retry_counter);
                mmceman_mcman_retry_counter--;
                continue;
            } else if (!ps2_cardman_is_accessible() && (ps2_cardman_get_state() == PS2_CM_STATE_GAMEID)) {
                /* game id card is not yet accessible */
                continue;
            }

            /* resp to 0x81 */
            ps2_card_backend->respond(0xFF);

            /* sub cmd */
            if (ps2_card_backend->receive(&cmd) == PS2_RECEIVE_RESET)
                continue;

            reset_bin_subcommand(cmd);
#ifdef OPENGATE_BIOS220_AUTH_RESET
            opengate_auth_reset_track(cmd);
            if(!opengate_reset220_auth_command(cmd) && !opengate_auth_media_ready())
                continue;
#endif
            log(LOG_TRACE, "%s: 0x81 %.02x\n", __func__, cmd);
            switch (cmd) {
                case PS2_SIO2_CMD_0x11: ps2_mc_cmd_0x11(); break;
                case PS2_SIO2_CMD_0x12: ps2_mc_cmd_0x12(); break;
                case PS2_SIO2_CMD_SET_ERASE_ADDRESS: ps2_mc_cmd_setEraseAddress(); break;
                case PS2_SIO2_CMD_SET_WRITE_ADDRESS: ps2_mc_cmd_setWriteAddress(); break;
                case PS2_SIO2_CMD_SET_READ_ADDRESS:
                    if (ps2_cardman_is_accessible())
                        ps2_mc_cmd_setReadAddress();
                    break;
                case PS2_SIO2_CMD_GET_SPECS: ps2_mc_cmd_getSpecs(); break;
                case PS2_SIO2_CMD_SET_TERMINATOR: ps2_mc_cmd_setTerminator(); break;
                case PS2_SIO2_CMD_GET_TERMINATOR: ps2_mc_cmd_getTerminator(); break;
                case PS2_SIO2_CMD_WRITE_DATA: ps2_mc_cmd_writeData(); break;
                case PS2_SIO2_CMD_READ_DATA:
                    if (ps2_cardman_is_accessible())
                        ps2_mc_cmd_readData();
                    break;
                case PS2_SIO2_CMD_COMMIT_DATA:
                    if (ps2_cardman_is_accessible())
                        ps2_mc_cmd_commitData();
                    break;
                case PS2_SIO2_CMD_ERASE:
                    if (ps2_cardman_is_accessible())
                        ps2_mc_cmd_erase();
                    break;
                case PS2_SIO2_CMD_BF: ps2_mc_cmd_0xBF(); break;
                case PS2_SIO2_CMD_AUTH_RESET: ps2_mc_auth_reset(); break;
                case PS2_SIO2_CMD_KEY_SELECT: ps2_mc_auth_keySelect(); break;
                case PS2_SIO2_CMD_AUTH:
                    if (ps2_magicgate)
                        ps2_mc_auth();
                    break;
                case PS2_SIO2_CMD_SESSION_KEY_0:
                case PS2_SIO2_CMD_SESSION_KEY_1: ps2_mc_sessionKeyEncr(); break;
                default: DPRINTF("Unknown Subcommand: %02x\n", cmd); break;
            }
        } else if (cmd == PS2_MMCEMAN_CMD_IDENTIFIER) {
#ifdef OPENGATE_BIOS220_AUTH_RESET
            if(!opengate_auth_media_ready())continue;
#endif
            /* resp to 0x8B */
            ps2_card_backend->respond(0xAA);

            /* sub cmd */
            receiveOrNextCmd(&cmd);
            reset_bin_record(5,cmd);

            switch (cmd)
            {
                case MMCEMAN_PING: ps2_mmceman_cmd_ping(); break;
                case MMCEMAN_GET_STATUS: ps2_mmceman_cmd_get_status(); break;
                case MMCEMAN_GET_CARD: ps2_mmceman_cmd_get_card(); break;
                case MMCEMAN_SET_CARD: ps2_mmceman_cmd_set_card(); break;
                case MMCEMAN_GET_CHANNEL: ps2_mmceman_cmd_get_channel(); break;
                case MMCEMAN_SET_CHANNEL: ps2_mmceman_cmd_set_channel(); break;
                case MMCEMAN_GET_GAMEID: ps2_mmceman_cmd_get_gameid(); break;
                case MMCEMAN_SET_GAMEID: ps2_mmceman_cmd_set_gameid(); break;
                case MMCEMAN_UNMOUNT_BOOTCARD: ps2_mmceman_cmd_unmount_bootcard(); break;
                case MMCEMAN_RESET: ps2_mmceman_cmd_reset(); break;
                case MMCEMAN_SET_CARD_CHANNEL: ps2_mmceman_cmd_set_card_channel(); break;
                case MMCEMAN_CMD_FS_OPEN: ps2_mmceman_cmd_fs_open(); break;
                case MMCEMAN_CMD_FS_CLOSE: ps2_mmceman_cmd_fs_close(); break;
                case MMCEMAN_CMD_FS_READ: ps2_mmceman_cmd_fs_read(); break;
                case MMCEMAN_CMD_FS_WRITE: ps2_mmceman_cmd_fs_write(); break;
                case MMCEMAN_CMD_FS_LSEEK: ps2_mmceman_cmd_fs_lseek(); break;
                case MMCEMAN_CMD_FS_REMOVE: ps2_mmceman_cmd_fs_remove(); break;
                case MMCEMAN_CMD_FS_MKDIR: ps2_mmceman_cmd_fs_mkdir(); break;
                case MMCEMAN_CMD_FS_RMDIR: ps2_mmceman_cmd_fs_rmdir(); break;
                case MMCEMAN_CMD_FS_DOPEN: ps2_mmceman_cmd_fs_dopen(); break;
                case MMCEMAN_CMD_FS_DCLOSE: ps2_mmceman_cmd_fs_dclose(); break;
                case MMCEMAN_CMD_FS_DREAD: ps2_mmceman_cmd_fs_dread(); break;
                case MMCEMAN_CMD_FS_GETSTAT: ps2_mmceman_cmd_fs_getstat(); break;
                case MMCEMAN_CMD_FS_RENAME: ps2_mmceman_cmd_fs_rename(); break;

                case MMCEMAN_CMD_FS_LSEEK64: ps2_mmceman_cmd_fs_lseek64(); break;
                case MMCEMAN_CMD_FS_READ_SECTOR: ps2_mmceman_cmd_fs_read_sector(); break;
                default: log(LOG_WARN, "Unknown Subcommand: %02x\n", cmd); break;
            }
        } else if (cmd == PS1_SIO2_CMD_IDENTIFIER) {
            settings_set_mode(MODE_TEMP_PS1);
            continue;
        } else {
            // not for us
            ps2_card_backend->abort();
            continue;
        }

        ps2_card_backend->finish();
    }
}

static void __no_inline_not_in_flash_func(mc_main)(void) {
    while (1) {
        while (!mc_enter_request) {}
        log(LOG_TRACE, "Entering memcard core\n");

        ps2_history_tracker_card_changed();
        memcard_running = 1;
        mmceman_transfer_stage = 0;
        mmceman_callback = NULL;

        log(LOG_TRACE, "Resetting PIO for PS2 memory card emulation\n");
        ps2_card_backend->reset();
        ps2_card_backend->startup();
        mc_enter_response = 1;
        mc_main_loop();
        ps2_card_backend->abort();
        ps2_card_backend->shutdown();

        log(LOG_TRACE, "%s exit\n", __func__);
        if (settings_get_mode(true) != MODE_PS2
            || settings_get_ps2_variant() != memcard_variant
            || settings_get_mca_enabled() != backend_mode
            || settings_get_usb_mode(true) == USB_MODE_MASS) {
            log(LOG_TRACE, "Mode, variant or USB profile changed, exiting memcard core\n");
            return;
        } else {
            mc_exit_response = 1;
            log(LOG_TRACE, "Mode still PS2, reinitializing memcard core\n");
        }
    }
}


void ps2_memory_card_main(void) {
    multicore_lockout_victim_init();
    memcard_variant = settings_get_ps2_variant();
    backend_mode = settings_get_mca_enabled();
    ps2_card_backend = ps2_card_backend_get();
    log(LOG_TRACE, "Secondary core!\n");
    ps2_card_backend->init();
    mc_main();
    ps2_card_backend->deinit();
    log(LOG_TRACE, "Secondary core exit!\n");
    mc_exit_response = 1;
}

void ps2_memory_card_exit(void) {
    uint64_t exit_timeout;
    if (!memcard_running)
        return;

    ps2_mc_exit_request = 1;
    exit_timeout = time_us_64() + (1000 * 1000);
    while (!mc_exit_response) {
        if (time_us_64() > exit_timeout) {
            log(LOG_ERROR, "MEMCARD EXIT TIMEOUT! This is an unrecoverable error! Rebooting...\n");
            watchdog_reboot(0, 0, 0);
            while (true) {
                tight_loop_contents();
            }
        }
        ps2_cardman_task();

        if (ps2_cardman_is_idle())
            ps2_mc_data_interface_task();
    };
    ps2_mc_exit_request = mc_exit_response = 0;
    memcard_running = 0;

    ps2_mmceman_rearm_retry_counter();
    log(LOG_TRACE, "MEMCARD EXIT END!\n");
}

void ps2_memory_card_enter(void) {
    if (memcard_running)
        return;

    generateIvSeedNonce();
    mc_enter_request = 1;
    while (!mc_enter_response) {}
    mc_enter_request = mc_enter_response = 0;
}
