#pragma once
#include <stdint.h>
/* Same GBRT header19 /12-byte records as legacy GATEB OB2 traces. */
void reset_bin_record(uint32_t event,uint32_t value);
void reset_bin_wire(uint32_t command,uint32_t now,uint32_t gap);
void reset_bin_subcommand(uint32_t command);
void reset_bin_task(void);
