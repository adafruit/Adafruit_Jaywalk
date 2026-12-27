// Four-wire JTAG scans on the Adafruit Jaywalk header.
#include "dap_jtag_ch32.h"

#include <Adafruit_Jaywalk.h>
#include <dap_config.h>

static bool active;
static uint32_t half_period_us = 5; // Default to at most 100 kHz.
#if defined(ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2) && \
    defined(SYSCLK_FREQ_96MHz_HSI)
#define JAYWALK_FAST_JTAG
static uint32_t clock_hz = 100000;
static_assert(PIN_DAP_SWCLK == PB3 && PIN_DAP_SWDIO == PA15 &&
                  PIN_DAP_TDO == PB4 && PIN_DAP_TDI == PB5,
              "JTAG fast path requires the Jaywalk pin mapping");
#endif

void dap_host_jtag_disconnect(void) {
  if (active) {
    DAP_CONFIG_nRESET_write(1); // Release the open-drain reset line.
    DAP_CONFIG_DISCONNECT();
    pinMode(PIN_DAP_TDI, INPUT);
    active = false;
  }
}

// TDI and TMS are set up with TCK low. The target changes TDO on the
// falling edge, so capture it before lowering TCK for the next bit.
static bool clock_bit(void) {
  delayMicroseconds(half_period_us);
  DAP_CONFIG_SWCLK_TCK_set();
  bool tdo = digitalRead(PIN_DAP_TDO);
  delayMicroseconds(half_period_us);
  DAP_CONFIG_SWCLK_TCK_clr();
  return tdo;
}

#ifdef JAYWALK_FAST_JTAG
// TCK starts and ends low. Shift LSB first and sample TDO on each high
// phase. SWJ_Sequence changes TMS instead of TDI and uses the same clock.
template <unsigned low_pad, unsigned high_pad>
static __attribute__((always_inline)) inline uint8_t
shift_fast(uint32_t data, unsigned bits, GPIO_TypeDef *port, uint32_t pin) {
  uint32_t captured = 0;
  for (unsigned bit = 0; bit < bits; bit++) {
    // The upper half of BSHR clears a pin; the lower half sets it.
    unsigned shift = ((~data) & 1U) << 4;
    port->BSHR = pin << shift;
    __asm__ volatile(".rept %0\n nop\n .endr" :: "i"(low_pad) : "memory");
    GPIOB->BSHR = GPIO_Pin_3;
    captured |= ((GPIOB->INDR >> 4) & 1U) << bit;
    data >>= 1;
    __asm__ volatile(".rept %0\n nop\n .endr" :: "i"(high_pad) : "memory");
    GPIOB->BCR = GPIO_Pin_3;
  }
  return captured;
}

// At nominal 96 MHz the 1, 2 and 4 MHz clocks take 96, 48 and 24 cycles.
// The pads account for GPIO access, TDO sampling and the loop branch.
// Keep the loop in fast flash so these measured timings hold.
DAP_CONFIG_PERFORMANCE_ATTR __attribute__((noinline, noclone))
static uint8_t shift_fast_byte(uint8_t data, uint8_t bits, GPIO_TypeDef *port,
                               uint32_t pin) {
  if (clock_hz >= 4000000) {
    return shift_fast<0, 1>(data, bits, port, pin);
  }
  if (clock_hz >= 2000000) {
    return shift_fast<13, 14>(data, bits, port, pin);
  }
  return shift_fast<37, 38>(data, bits, port, pin);
}
#endif

static uint8_t shift_bits(uint8_t data, uint8_t bits, bool tms) {
#ifdef JAYWALK_FAST_JTAG
  if (clock_hz >= 1000000) {
    return shift_fast_byte(data, bits, tms ? GPIOA : GPIOB,
                           tms ? GPIO_Pin_15 : GPIO_Pin_5);
  }
#endif
  uint8_t captured = 0;
  for (uint8_t bit = 0; bit < bits; bit++) {
    if (tms) {
      DAP_CONFIG_SWDIO_TMS_write((data >> bit) & 1);
    } else {
      digitalWrite(PIN_DAP_TDI, (data >> bit) & 1);
    }
    if (clock_bit()) {
      captured |= 1U << bit;
    }
  }
  return captured;
}

static uint8_t sequence_bits(uint8_t info) {
  uint8_t bits = info & 0x3f;
  return bits ? bits : 64;
}

static uint16_t jtag_sequence(const uint8_t *req, uint16_t len, uint8_t *resp) {
  if (!active || len < 2 || !req[1] || len > DAP_CONFIG_PACKET_SIZE) {
    return 2;
  }
  // Validate the whole packet before changing the TAP state. Each captured
  // byte has a corresponding TDI byte in the request, so the reply also fits.
  uint16_t offset = 2;
  for (unsigned seq = 0; seq < req[1]; seq++) {
    if (offset >= len) {
      return 2;
    }
    uint8_t bits = sequence_bits(req[offset++]);
    offset += (bits + 7) / 8;
  }
  if (offset > len) {
    return 2;
  }

  offset = 2;
  uint16_t out = 2;
  DAP_CONFIG_SWCLK_TCK_clr();
  for (unsigned seq = 0; seq < req[1]; seq++) {
    uint8_t info = req[offset++];
    DAP_CONFIG_SWDIO_TMS_write(info & 0x40);
    uint8_t bits = sequence_bits(info);
    while (bits) {
      uint8_t tdi = req[offset++];
      uint8_t n = bits < 8 ? bits : 8;
      uint8_t tdo = shift_bits(tdi, n, false);
      if (info & 0x80) {
        resp[out++] = tdo;
      }
      bits -= n;
    }
  }
  resp[1] = DAP_OK;
  return out;
}

// Arm JTAG-DP accesses for hosts such as pyOCD and probe-rs, which leave the
// scans to the probe. OpenOCD builds its own scans with JTAG_Sequence.
static const uint8_t MAX_TAPS = 8;
static const uint8_t DP_IR_LENGTH = 4;
enum { IR_ABORT = 0x8, IR_DPACC = 0xa, IR_APACC = 0xb, IR_IDCODE = 0xe };
static const uint8_t READ_RDBUFF = DAP_TRANSFER_RnW | (3 << 2); // DP 0xC
static const uint8_t MATCH_VALUE = 1 << 4;
static const uint8_t MATCH_MASK = 1 << 5;

static uint8_t tap_count;
static uint8_t tap_index;
static uint8_t tap_ir_length[MAX_TAPS];
static int current_ir = -1; // Instruction in the selected TAP, -1 if unknown.
static uint8_t idle_cycles;
static uint16_t wait_retries = 100;
static uint16_t match_retries;
static uint32_t match_mask;

static uint32_t get_word(const uint8_t *p) {
  return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}

static void put_word(uint8_t *p, uint32_t value) {
  for (unsigned i = 0; i < 4; i++) {
    p[i] = value >> (8 * i);
  }
}

static uint32_t shift_data(uint32_t value, unsigned bits) {
  uint32_t captured = 0;
  for (unsigned i = 0; i < bits; i += 8) {
    unsigned n = bits - i < 8 ? bits - i : 8;
    captured |= uint32_t(shift_bits(value >> i, n, false)) << i;
  }
  return captured;
}

// Shift the register of the selected TAP, with ones for the TAPs around it.
// The last bit moves the TAP out of its shift state, then back to Idle.
static uint32_t shift_register(uint32_t value, unsigned bits, unsigned after) {
  unsigned body = after ? bits : bits - 1;
  uint32_t captured = shift_data(value, body);
  while (after > 1) {
    shift_bits(1, 1, false);
    after--;
  }
  digitalWrite(PIN_DAP_TDI, after ? 1 : (value >> (bits - 1)) & 1);
  uint32_t last = shift_bits(1, 1, true) & 1; // Exit1
  if (body < bits) {
    captured |= last << (bits - 1);
  }
  shift_bits(0b01, 2, true); // Update, Idle
  return captured;
}

static void write_ir(uint8_t ir) {
  if (current_ir == ir) {
    return;
  }
  // The first TAP in the chain is nearest TDO, so its bits go out first.
  unsigned before = 0, after = 0;
  for (unsigned i = 0; i < tap_count; i++) {
    if (i < tap_index) {
      before += tap_ir_length[i];
    } else if (i > tap_index) {
      after += tap_ir_length[i];
    }
  }
  shift_bits(0b0011, 4, true); // Idle to Shift-IR
  while (before--) {
    shift_bits(1, 1, false);
  }
  shift_register(ir, DP_IR_LENGTH, after);
  current_ir = ir;
}

static void begin_dr(void) {
  shift_bits(0b001, 3, true); // Idle to Shift-DR
  for (unsigned i = 0; i < tap_index; i++) {
    shift_bits(1, 1, false); // BYPASS is one bit per TAP.
  }
}

// One DPACC or APACC scan. A read returns the result of the scan
// before it, so callers collect the last value from RDBUFF.
static uint8_t scan_dp(uint8_t ir, uint8_t request, uint32_t *data) {
  write_ir(ir);
  uint8_t ack = 0;
  for (unsigned retry = 0; retry <= wait_retries; retry++) {
    begin_dr();
    ack = shift_data(request >> 1, 3);
    uint32_t value =
        shift_register(*data, 32, tap_count - tap_index - 1);
    for (unsigned i = 0; i < idle_cycles; i += 8) {
      shift_bits(0, idle_cycles - i < 8 ? idle_cycles - i : 8, true);
    }
    if (ack == 0x2) {
      if (request & DAP_TRANSFER_RnW) {
        *data = value;
      }
      return DAP_TRANSFER_OK;
    }
    if (ack != 0x1) {
      return DAP_TRANSFER_INVALID;
    }
  }
  return DAP_TRANSFER_WAIT;
}

static uint8_t scan_request(uint8_t request, uint32_t *data) {
  return scan_dp(request & DAP_TRANSFER_APnDP ? IR_APACC : IR_DPACC, request,
                 data);
}

static uint8_t read_rdbuff(uint32_t *data) {
  *data = 0;
  return scan_dp(IR_DPACC, READ_RDBUFF, data);
}

static bool select_tap(uint8_t index) {
  if (!active || index >= tap_count || tap_ir_length[index] != DP_IR_LENGTH) {
    return false;
  }
  if (index != tap_index) {
    tap_index = index;
    current_ir = -1;
  }
  return true;
}

static uint16_t jtag_configure(const uint8_t *req, uint16_t len,
                               uint8_t *resp) {
  if (len < 2 || !req[1] || req[1] > MAX_TAPS || len < 2 + req[1]) {
    return 2;
  }
  tap_count = req[1];
  memcpy(tap_ir_length, &req[2], tap_count);
  tap_index = 0;
  current_ir = -1;
  resp[1] = DAP_OK;
  return 2;
}

static uint16_t jtag_idcode(const uint8_t *req, uint16_t len, uint8_t *resp) {
  uint32_t idcode = 0;
  if (len >= 2 && select_tap(req[1])) {
    write_ir(IR_IDCODE);
    begin_dr();
    idcode = shift_register(0, 32, tap_count - tap_index - 1);
    resp[1] = DAP_OK;
  }
  put_word(&resp[2], idcode);
  return 6;
}

// Reads are collected one scan late: each accepted read returns the value of
// the one before it, and the last comes from RDBUFF.
static uint16_t jtag_transfer(const uint8_t *req, uint16_t len, uint8_t *resp) {
  uint16_t in = 3, out = 3;
  uint8_t done = 0, ack = DAP_TRANSFER_INVALID;
  bool pending = false, wrote = false;
  uint32_t data = 0;
  resp[1] = 0;
  resp[2] = ack;
  if (len < 3 || !select_tap(req[1])) {
    return 3;
  }
  while (done < req[2]) {
    if (in >= len) {
      ack = DAP_TRANSFER_INVALID;
      break;
    }
    uint8_t request = req[in++];
    bool read = request & DAP_TRANSFER_RnW;
    bool match = read && (request & MATCH_VALUE);
    uint32_t value = 0;
    if (!read || match) {
      if (in + 4 > len) {
        ack = DAP_TRANSFER_INVALID;
        break;
      }
      value = get_word(&req[in]);
      in += 4;
    }
    if (pending) {
      // Another plain read also returns the pending value.
      bool chain = read && !match;
      data = 0;
      ack = chain ? scan_request(request, &data) : read_rdbuff(&data);
      if (ack == DAP_TRANSFER_OK && out + 4 > DAP_CONFIG_PACKET_SIZE) {
        ack = DAP_TRANSFER_INVALID; // More reads than one reply can hold.
      }
      if (ack != DAP_TRANSFER_OK) {
        break;
      }
      put_word(&resp[out], data);
      out += 4;
      pending = chain;
      if (chain) {
        done++;
        continue;
      }
    }
    if (match) {
      wrote = false;
      unsigned tries = 0;
      do {
        data = 0;
        ack = scan_request(request, &data);
        if (ack == DAP_TRANSFER_OK) {
          ack = read_rdbuff(&data);
        }
      } while (ack == DAP_TRANSFER_OK && (data & match_mask) != value &&
               tries++ < match_retries);
      if (ack == DAP_TRANSFER_OK && (data & match_mask) != value) {
        ack |= DAP_TRANSFER_MISMATCH;
      }
    } else if (read) {
      wrote = false;
      data = 0;
      ack = scan_request(request, &data);
      pending = ack == DAP_TRANSFER_OK;
    } else if (request & MATCH_MASK) {
      match_mask = value;
      ack = DAP_TRANSFER_OK;
    } else {
      ack = scan_request(request, &value);
      wrote = ack == DAP_TRANSFER_OK;
    }
    if (ack != DAP_TRANSFER_OK) {
      break;
    }
    done++;
  }
  if (ack == DAP_TRANSFER_OK && (pending || wrote)) {
    ack = read_rdbuff(&data); // Also waits for the last write to finish.
    if (pending) {
      if (ack == DAP_TRANSFER_OK && out + 4 > DAP_CONFIG_PACKET_SIZE) {
        ack = DAP_TRANSFER_INVALID;
      }
      if (ack == DAP_TRANSFER_OK) {
        put_word(&resp[out], data);
        out += 4;
        pending = false;
      }
    }
  }
  if (pending) {
    done--; // The last read has no value to return.
  }
  resp[1] = done;
  resp[2] = ack;
  return out;
}

static uint16_t jtag_transfer_block(const uint8_t *req, uint16_t len,
                                    uint8_t *resp) {
  uint16_t done = 0, out = 4;
  uint8_t ack = DAP_TRANSFER_INVALID;
  if (len >= 5 && select_tap(req[1])) {
    uint16_t count = req[2] | (uint16_t(req[3]) << 8);
    uint8_t request = req[4];
    uint32_t data = 0;
    if (request & DAP_TRANSFER_RnW) {
      if (count && count <= (DAP_CONFIG_PACKET_SIZE - 4) / 4) {
        ack = scan_request(request, &data); // Discard the stale value.
        while (ack == DAP_TRANSFER_OK && done < count) {
          data = 0;
          ack = done + 1 < count ? scan_request(request, &data)
                                 : read_rdbuff(&data);
          if (ack == DAP_TRANSFER_OK) {
            put_word(&resp[out], data);
            out += 4;
            done++;
          }
        }
      }
    } else if (count && count <= (len - 5) / 4) {
      do {
        data = get_word(&req[5 + 4 * done]);
        ack = scan_request(request, &data);
      } while (ack == DAP_TRANSFER_OK && ++done < count);
      if (ack == DAP_TRANSFER_OK) {
        ack = read_rdbuff(&data); // Wait for the last write to finish.
      }
    }
  }
  resp[1] = done;
  resp[2] = done >> 8;
  resp[3] = ack;
  return out;
}

// Return zero to pass a command on to the existing SWD engine.
uint16_t dap_host_jtag_request(uint8_t *req, uint16_t len, uint8_t *resp) {
  resp[0] = req[0];
  resp[1] = DAP_ERROR;
  if (req[0] == ID_DAP_CONNECT) {
    dap_host_jtag_disconnect();
    if (len < 2) {
      resp[1] = 0;
      return 2;
    }
    if (req[1] != DAP_PORT_JTAG) {
      return 0;
    }
    // Release any previous SWD session before taking over the shared signals.
    uint8_t disconnect[] = {ID_DAP_DISCONNECT};
    dap_process_request(disconnect, resp);
    // Set the idle levels before driving the lines to avoid an extra TCK edge.
    DAP_CONFIG_SWCLK_TCK_clr();
    DAP_CONFIG_SWDIO_TMS_set();
    DAP_CONFIG_nRESET_write(1);
    DAP_CONFIG_CH32_mode(SWCLK_PORT, SWCLK_PINMASK, DAP_CH32_CFG_OUT_PP_2MHZ);
    DAP_CONFIG_SWDIO_TMS_out();
    digitalWrite(PIN_DAP_TDI, LOW);
    pinMode(PIN_DAP_TDI, OUTPUT);
    pinMode(PIN_DAP_TDO, INPUT);
    active = true;
    current_ir = -1;
    resp[0] = ID_DAP_CONNECT;
    resp[1] = DAP_PORT_JTAG;
    return 2;
  }
  if (req[0] == ID_DAP_JTAG_SEQUENCE) {
    current_ir = -1; // The host may load any instruction.
    return jtag_sequence(req, len, resp);
  }
  if (req[0] == ID_DAP_JTAG_CONFIGURE) {
    return jtag_configure(req, len, resp);
  }
  if (req[0] == ID_DAP_JTAG_IDCODE) {
    return jtag_idcode(req, len, resp);
  }
  if (req[0] == ID_DAP_TRANSFER_CONFIGURE && len >= 6) {
    idle_cycles = req[1];
    wait_retries = req[2] | (uint16_t(req[3]) << 8);
    match_retries = req[4] | (uint16_t(req[5]) << 8);
    return 0; // The SWD engine keeps its own copy.
  }
  if (req[0] == ID_DAP_SWJ_CLOCK && len >= 5) {
    uint32_t hz = req[1] | (uint32_t(req[2]) << 8) |
                  (uint32_t(req[3]) << 16) | (uint32_t(req[4]) << 24);
    if (hz) {
      half_period_us = 1 + (500000U - 1) / hz;
#ifdef JAYWALK_FAST_JTAG
      clock_hz = hz;
#endif
      // Let the host clock handler configure SWD too. A port change can
      // follow without another SWJ_Clock request.
      return 0;
    }
    if (active) {
      return 2;
    }
  }
  if (!active) {
    return 0;
  }
  switch (req[0]) {
  case ID_DAP_TRANSFER:
    return jtag_transfer(req, len, resp);
  case ID_DAP_TRANSFER_BLOCK:
    return jtag_transfer_block(req, len, resp);
  case ID_DAP_SWJ_PINS:
    if (len < 7) {
      return 2;
    }
    if (req[2] & DAP_SWJ_TDI) {
      digitalWrite(PIN_DAP_TDI, (req[1] & DAP_SWJ_TDI) != 0);
    }
    dap_process_request(req, resp); // Shared clock, mode select and reset.
    if (digitalRead(PIN_DAP_TDI)) {
      resp[1] |= DAP_SWJ_TDI;
    }
    if (digitalRead(PIN_DAP_TDO)) {
      resp[1] |= DAP_SWJ_TDO;
    }
    return 2;
  case ID_DAP_SWJ_SEQUENCE: {
    if (len < 2) {
      return 2;
    }
    unsigned bits = req[1] ? req[1] : 256;
    if (2 + (bits + 7) / 8 > len) {
      return 2;
    }
    current_ir = -1; // The sequence may reset the TAPs.
    DAP_CONFIG_SWCLK_TCK_clr();
    for (unsigned i = 0; i < bits; i += 8) {
      unsigned remaining = bits - i;
      shift_bits(req[2 + i / 8], remaining < 8 ? remaining : 8, true);
    }
    resp[1] = DAP_OK;
    return 2;
  }
  case ID_DAP_WRITE_ABORT:
    if (len >= 6 && select_tap(req[1])) {
      write_ir(IR_ABORT);
      begin_dr();
      shift_data(0, 3); // The reply is not an ACK, so scan only once.
      shift_register(get_word(&req[2]), 32, tap_count - tap_index - 1);
      resp[1] = DAP_OK;
    }
    return 2;
  case ID_DAP_SWD_CONFIGURE:
    return 2;
  default:
    return 0;
  }
}
