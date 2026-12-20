// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <stdint.h>

#ifdef __cplusplus
bool beginProbe();
extern "C" {
#endif

// minichlink HID feature report IDs. The host uses one extra header byte.
enum {
  REPORT_SMALL = 0xaa, REPORT_MEDIUM = 0xab, REPORT_LARGE = 0xac,
  REPORT_LEGACY = 0xad, REPORT_FULL = 0xae,
  MAX_REPORT = 265, MAX_REPLY = 254, REPLY_BUSY = 255,
  MODE_SWIO = 1, MODE_RVSWD = 2
};

void funprogReset(void);
uint8_t funprogRun(uint8_t *packet, unsigned size, uint8_t *reply, unsigned room);

// Board-specific register transport.
void probePins(int mode);
void probeDelay(uint16_t us);
int probeTransfer(int mode, uint8_t reg, uint32_t *value, int write);

#ifdef __cplusplus
}
#endif
