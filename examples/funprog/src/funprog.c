// SPDX-License-Identifier: MIT
// Adapted from cnlohr/ch32fun minichlink/funprog/funprog_logic.h.
// https://github.com/cnlohr/ch32fun/tree/5141be025c141ef7923885dec5e8676fda148d05/minichlink/funprog
// upstream/ contains its v5.40 register and flash engine, with aligned tag
// reads, disabled unused helpers and error propagation on failed transfers.
// See upstream/LICENSE.txt. Keep the target code independent of the host's
// WCH headers, which define similar register names for a different chip.
#include <string.h>
#include "funprog.h"
#include "upstream/funprog_version.h"

#define CH5xx_SUPPORT 0
#define OLD_SWD_SUPPORT 0
#define IRAM
#define FUN_PRINTF_DEBUG(...)
#include "upstream/funprog_rvswdio.h"

static struct SWIOState target;
static int busError;

static void ConfigureIOForRVSWIO(struct SWIOState *s) {
  probePins(MODE_SWIO);
}

static void ConfigureIOForRVSWD(struct SWIOState *s) {
  probePins(MODE_RVSWD);
}

static void SetProtocolSpeed(struct SWIOState *s, enum ProtocolSpeed speed) {
  // The Jaywalk SWIO driver uses fixed, timer-based pulse widths.
  s->protocol_speed = speed;
}

static void MCFWriteReg32(struct SWIOState *s, uint8_t reg, uint32_t value) {
  if (probeTransfer(s->opmode, reg, &value, 1)) {
    busError = -1;
  }
}

static int MCFReadReg32(struct SWIOState *s, uint8_t reg, uint32_t *value) {
  *value = 0;
  if (probeTransfer(s->opmode, reg, value, 0)) {
    busError = -1;
    return -1;
  }
  return 0;
}

void funprogReset(void) {
  ResetInternalProgrammingState(&target);
  probePins(0);
}

static uint32_t read32(const uint8_t *p) {
  uint32_t value;
  memcpy(&value, p, sizeof(value));
  return value;
}

static void wordReply(uint8_t *out, int status, uint32_t value) {
  if (busError) status = busError;
  if (status) value = 0;
  out[0] = status;
  memcpy(out + 1, &value, 4);
}

// These are the v5 funprog commands emitted by pgm-esp32s2-ch32xx.c.
// 0xff terminates a batch. A single report may hold several memory reads.
uint8_t funprogRun(uint8_t *p, unsigned size, uint8_t *out, unsigned room) {
  uint8_t *end = p + size;
  unsigned used = 0;
  if (room > MAX_REPLY) {
    room = MAX_REPLY; // 0xff in the response length means "still working".
  }

  while (p < end && *p != 0xff) {
    uint8_t op = *p++;
    uint32_t value = 0;
    int status = 0;
    busError = 0;
    if (op != 0xfe) {
      // Register numbers are biased by one so register 0x7f fits.
      uint8_t reg = (op >> 1) + 1;
      if (op & 1) {
        if (end - p < 4) goto invalid;
        if (reg >= DMPROGBUF0 && reg <= DMPROGBUF7) {
          target.statetag = STTAG("XXXX");
        }
        MCFWriteReg32(&target, reg, read32(p));
        p += 4;
        continue;
      }
      if (room - used < 5) goto invalid;
      status = MCFReadReg32(&target, reg, &value);
      wordReply(out + used, status, value);
      used += 5;
      continue;
    }

    if (p == end) goto invalid;
    op = *p++;
    switch (op) {
    case 0xfd: // Select RISC-V mode and return version and capabilities.
      if (p == end || *p++ != 0 || room - used < 5) goto invalid;
      funprogReset();
      out[used++] = PROGRAMMER_VERSION_MAJOR;
      out[used++] = 0;
      out[used++] = PROGRAMMER_VERSION_MINOR;
      out[used++] = 0; // No assigned funprog board type yet.
      out[used++] = 0x80; // USB HID
      continue;
    case 0x01:
    case 0x0e: // Probe SWIO first, then the two-wire WCH interface.
      funprogReset();
      status = InitializeSWDSWIO(&target);
      if (status) funprogReset();
      busError = 0; // A failed first transport is normal during discovery.
      if (op == 0x01) continue;
      break;
    case 0x02: // Power is manual on Jaywalk. Release the pins.
    case 0x0a: // Clear the programming state.
      funprogReset();
      continue;
    case 0x03: // Power on (manual)
      continue;
    case 0x04:
      if (end - p < 2) goto invalid;
      probeDelay(p[0] | (p[1] << 8));
      p += 2;
      continue;
    case 0x05:
      VoidHighLevelState(&target);
      continue;
    case 0x06:
      status = WaitForFlash(&target);
      break;
    case 0x07:
      status = WaitForDoneOp(&target);
      break;
    case 0x08: // Write a word.
      if (end - p < 8) goto invalid;
      status = WriteWord(&target, read32(p), read32(p + 4));
      p += 8;
      break;
    case 0x09: // Read a word.
      if (end - p < 4 || room - used < 5) goto invalid;
      status = ReadWord(&target, read32(p), &value);
      p += 4;
      wordReply(out + used, status, value);
      used += 5;
      continue;
    case 0x0b: // Erase and write a 64-byte page.
    case 0x12: { // Current minichlink sends length, erase, address, data.
      uint8_t erase = 1;
      if (op == 0x12) {
        if (end - p < 2 || p[0] != 64 || p[1] > 1) goto invalid;
        erase = p[1];
        p += 2;
      }
      if (end - p < 68 || (read32(p) & 63) || used == room) goto invalid;
      status = WriteBlock(&target, read32(p), p + 4, 64, erase);
      p += 68;
      break;
    }
    case 0x0d: // Debug printf mailbox, up to seven characters per poll.
      if (end - p < 8 || room - used < 9) goto invalid;
      status = PollTerminal(&target, out + used + 1, room - used - 1,
                            read32(p), read32(p + 4));
      p += 8;
      out[used++] = status;
      if (status > 0) used += status;
      continue;
    case 0x10: // Six identification bytes, preceded by the chip marker.
      if (room - used < 7) goto invalid;
      out[used++] = 0xce;
      if (DetermineChipTypeAndSectorInfo(&target, out + used) || busError) {
        memset(out + used, 0, 6);
      }
      used += 6;
      continue;
    case 0xef:
      funprogReset();
      return used;
    default:
      goto invalid;
    }
    if (used == room) goto invalid;
    out[used++] = busError ? busError : status;
  }
  return used;

invalid:
  if (used < room) out[used++] = 0xff; // Error inside the length-prefixed reply.
  return used;
}
