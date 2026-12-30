/*!
 * @file host_requests.cpp
 *
 * Runs CMSIS-DAP commands from a PC host on the probe engine. Three
 * adjustments are made before a command reaches the engine:
 *
 * - DAP_TransferConfigure: idle cycles raised to DAP_HOST_MIN_IDLE_CYCLES
 * - DAP_SWJ_Clock: use a calibrated SWD rate when available, otherwise
 *   convert the requested frequency to the engine's delay count
 * - DAP_Info protocol version: reflect the SWD commands in the linked engine
 *
 */

#include "host_requests.h"

#include <Adafruit_Jaywalk.h>
#include <Arduino.h>
#include <dap_config.h>

#include "dap_jtag_ch32.h"
#include "dap_swo_ch32.h"

// CH32V203 SWD timing, measured: per half SWCLK period, about 56 CPU cycles
// plus 5.06 per delay unit. Rounded so SWCLK stays at or below the request.
static const uint32_t HALF_PERIOD_OVERHEAD = 52;
static const uint32_t DELAY_LOOP_CYCLES = 5;

static uint32_t get32(const uint8_t *p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v) {
  p[0] = v;
  p[1] = v >> 8;
  p[2] = v >> 16;
  p[3] = v >> 24;
}

// Trace uses the existing command endpoint.
static uint8_t swo_transport;
static uint8_t swo_mode;

#ifdef ID_DAP_SWD_SEQUENCE
static const char protocol_version[] = "1.20";

static unsigned swd_sequence_bytes(uint8_t info) {
  unsigned bits = info & 0x3f;
  return bits ? (bits + 7) / 8 : 8; // Zero encodes 64 clocks.
}

// A capture consumes space only in the reply. Validate both packets before
// clocking the target so a malformed command cannot leave it half-selected.
static uint16_t swd_sequence(uint8_t* req, uint16_t len, uint8_t* resp) {
  resp[0] = ID_DAP_SWD_SEQUENCE;
  resp[1] = DAP_ERROR;
  if (len < 2 || len > DAP_CONFIG_PACKET_SIZE || !req[1]) {
    return 2;
  }
  uint16_t in = 2, out = 2;
  for (unsigned i = 0; i < req[1]; i++) {
    if (in >= len) {
      return 2;
    }
    uint8_t info = req[in++];
    unsigned bytes = swd_sequence_bytes(info);
    if (info & 0x80) {
      out += bytes;
    } else {
      in += bytes;
    }
    if ((info & 0x40) || in > len || out > DAP_CONFIG_PACKET_SIZE) {
      return 2;
    }
  }
  in = out = 2;
  for (unsigned i = 0; i < req[1]; i++) {
    uint8_t info = req[in++];
    unsigned bytes = swd_sequence_bytes(info);
    bool capture = (info & 0x80) != 0;
    if (!dap_swd_sequence(info, capture ? &resp[out] : &req[in],
                          i + 1 == req[1])) {
      return 2;
    }
    if (capture) {
      out += bytes;
    } else {
      in += bytes;
    }
  }
  resp[1] = DAP_OK;
  return out;
}
#else
static const char protocol_version[] = "1.10";
#endif

/*! @brief Handle a SWO request, or return zero for another command.
 * @param req Request packet.
 * @param len Received length in bytes.
 * @param resp Response packet.
 * @return Response length, or zero if not a SWO command.
 */
static uint32_t swo_request(const uint8_t *req, uint16_t len, uint8_t *resp) {
  resp[0] = req[0];
  switch (req[0]) {
  case SWO_TRANSPORT:
  case SWO_MODE:
    // Transport: 0 = none, 1 = DAP_SWO_Data. Mode: 0 = off, 1 = UART.
    resp[1] = DAP_ERROR;
    if (len >= 2 && req[1] <= 1) {
      dap_swo_stop();
      if (req[0] == SWO_TRANSPORT) {
        swo_transport = req[1];
      } else {
        swo_mode = req[1];
      }
      resp[1] = DAP_OK;
    }
    return 2;
  case SWO_BAUDRATE:
    put32(&resp[1], len >= 5 ? dap_swo_baudrate(get32(&req[1])) : 0);
    return 5;
  case SWO_CONTROL:
    resp[1] = DAP_ERROR;
    if (len >= 2 && req[1] == 0) {
      dap_swo_stop();
      resp[1] = DAP_OK;
    } else if (len >= 2 && req[1] == 1 && swo_transport == 1 &&
               swo_mode == 1 && dap_swo_start()) {
      resp[1] = DAP_OK;
    }
    return 2;
  case SWO_STATUS:
    put32(&resp[2], dap_swo_available());
    resp[1] = dap_swo_status(); // The count snapshot can latch an overrun.
    return 6;
  case SWO_DATA: {
    uint16_t count = len >= 3 ? req[1] | (req[2] << 8) : 0;
    if (count > DAP_CONFIG_PACKET_SIZE - 4) {
      count = DAP_CONFIG_PACKET_SIZE - 4;
    }
    count = dap_swo_read(&resp[4], count);
    resp[1] = dap_swo_status();
    resp[2] = count;
    resp[3] = count >> 8;
    return 4 + count;
  }
  default:
    return 0;
  }
}

/*! @brief Release trace capture when USB or the debug session disconnects. */
void dap_host_disconnect(void) {
  dap_host_jtag_disconnect();
  dap_swo_stop();
  swo_transport = 0;
  swo_mode = 0;
}

// SWCLK in Hz -> engine delay count
static uint32_t clock_delay(uint32_t hz) {
  if (hz == 0) {
    hz = 1;
  }
  uint32_t half = SystemCoreClock / 2U / hz;
  if (half <= HALF_PERIOD_OVERHEAD) {
    return 0;
  }
  return (half - HALF_PERIOD_OVERHEAD + DELAY_LOOP_CYCLES - 1U) /
         DELAY_LOOP_CYCLES;
}

// CMSIS-DAP request bits (DAP_Transfer / DAP_TransferBlock)
static const uint8_t TRANSFER_RnW = 1 << 1;
static const uint8_t TRANSFER_MATCH_VALUE = 1 << 4;

// Exact length of the engine's response to a request
static uint32_t response_length(const uint8_t *req, uint16_t len,
                                const uint8_t *resp) {
  if (resp[0] == ID_DAP_INVALID) {
    return 1; // unknown command
  }
  switch (req[0]) {
  case ID_DAP_TRANSFER_ABORT:
    return 0; // no response
  case ID_DAP_INFO:
    return 2 + resp[1];
  case ID_DAP_TRANSFER: {
    // [cmd, count, ack, data of each completed read]
    uint32_t words = 0;
    uint16_t i = 3; // first transfer request: [cmd, index, count, ...]
    for (uint8_t n = 0; n < resp[1] && i < len; n++) {
      uint8_t request = req[i++];
      if (!(request & TRANSFER_RnW)) {
        i += 4; // write data
      } else if (request & TRANSFER_MATCH_VALUE) {
        i += 4; // match value, no data returned
      } else {
        words++;
      }
    }
    return 3 + 4 * words;
  }
  case ID_DAP_TRANSFER_BLOCK: {
    // [cmd, count (2), ack, data if reading]; request [cmd, index, count
    // (2), request]
    uint32_t count = resp[1] | (resp[2] << 8);
    return 4 + ((len > 4 && (req[4] & TRANSFER_RnW)) ? 4 * count : 0);
  }
  case ID_DAP_RESET_TARGET:
    return 3;
  case ID_DAP_JTAG_IDCODE:
    return 6;
  default:
    return 2; // command + status
  }
}

/*!
 * @brief Run one command from the host.
 * @param request Command packet (modified in place by the adjustments).
 * @param len Command length.
 * @param response Receives the response packet (DAP_CONFIG_PACKET_SIZE).
 * @return Response length (0: send no response).
 */
uint32_t dap_host_request(uint8_t *request, uint16_t len, uint8_t *response) {
  if (!len) {
    return 0;
  }
#ifdef ID_DAP_SWD_SEQUENCE
  if (request[0] == ID_DAP_SWD_SEQUENCE) {
    return swd_sequence(request, len, response);
  }
#endif
  // LED_BUILTIN is the active-high TX activity LED. Acknowledge host
  // connection status without letting it latch that LED on after disconnect.
  if (request[0] == ID_DAP_LED) {
    response[0] = ID_DAP_LED;
    response[1] = len >= 3 ? DAP_OK : DAP_ERROR;
    return 2;
  }
  if (request[0] == ID_DAP_DISCONNECT) {
    dap_host_disconnect();
  }
  if (len >= 2 && request[0] == ID_DAP_CONNECT && request[1] == DAP_PORT_JTAG) {
    dap_host_disconnect(); // SWO and TDO share a header pin.
  }
  uint16_t jtag_length = dap_host_jtag_request(request, len, response);
  if (jtag_length) {
    return jtag_length;
  }
  uint32_t swo_length = swo_request(request, len, response);
  if (swo_length) {
    return swo_length;
  }
  if (len >= 2 && request[0] == ID_DAP_INFO &&
      request[1] == SWO_INFO_BUFFER_SIZE) {
    response[0] = ID_DAP_INFO;
    response[1] = 4;
    put32(&response[2], DAP_SWO_BUFFER_SIZE);
    return 6;
  }
  if (len >= 2 && request[0] == ID_DAP_TRANSFER_CONFIGURE &&
      request[1] < DAP_HOST_MIN_IDLE_CYCLES) {
    request[1] = DAP_HOST_MIN_IDLE_CYCLES;
  }
  if (len >= 5 && request[0] == ID_DAP_SWJ_CLOCK) {
    uint32_t hz = get32(&request[1]);
    if (dap_adapter_select_swd_clock(hz)) {
      response[0] = ID_DAP_SWJ_CLOCK;
      response[1] = DAP_OK;
      return 2;
    }
    put32(&request[1], clock_delay(hz));
  }
  dap_process_request(request, response);

  if (len >= 2 && request[0] == ID_DAP_INFO) {
    uint8_t id = request[1];
    if (id == DAP_INFO_CAPABILITIES) {
      // Advertise four-wire JTAG and UART SWO on the command endpoint.
      response[2] |= DAP_PORT_JTAG | (1 << 2);
    }
    if (id == DAP_INFO_PRODUCT) {
      response[1] = sizeof(JAYWALK_USB_PRODUCT);
      memcpy(&response[2], JAYWALK_USB_PRODUCT, sizeof(JAYWALK_USB_PRODUCT));
    } else if (id == DAP_INFO_FW_VER) {
      response[1] = sizeof(protocol_version);
      memcpy(&response[2], protocol_version, sizeof(protocol_version));
    } else if (id == DAP_INFO_SER_NUM) {
      // Match the USB serial number (UTF-16, text starts at index 1).
      uint16_t serial[33];
      uint8_t count = TinyUSBDevice.getSerialDescriptor(serial);
      for (uint8_t i = 0; i < count; i++) {
        response[2 + i] = serial[1 + i];
      }
      response[2 + count] = 0;
      response[1] = count + 1;
    } else if (!((id >= 0x01 && id <= 0x06) || id == 0xF0 || id == 0xFE ||
                 id == 0xFF)) {
      response[1] = 0; // not provided by the engine
    }
  }
  return response_length(request, len, response);
}
