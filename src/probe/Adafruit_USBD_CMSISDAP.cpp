/*!
 * @file Adafruit_USBD_CMSISDAP.cpp
 *
 * CMSIS-DAP v2 USB interface.
 *
 */

#include "Adafruit_USBD_CMSISDAP.h"

#if defined(USE_TINYUSB)

#include <Adafruit_Jaywalk.h>
#include <dap_config.h>

#include "dap_usb_driver.h"
#include "host_requests.h"

static const uint8_t RX_ACTIVITY = 1;
static const uint8_t TX_ACTIVITY = 2;
static uint8_t pending_activity;

// Every transfer sends bits to the target. A reply containing captured
// SWD data or JTAG TDO also lights RX.
static void note_debug_activity(const uint8_t *resp, uint32_t len) {
  uint32_t header;
  switch (resp[0]) {
  case ID_DAP_TRANSFER:
    header = 3; // command, transfer count, ACK
    break;
  case ID_DAP_TRANSFER_BLOCK:
    header = 4; // command, 16-bit count, ACK
    break;
  case ID_DAP_JTAG_SEQUENCE:
#ifdef ID_DAP_SWD_SEQUENCE
  case ID_DAP_SWD_SEQUENCE:
#endif
  case ID_DAP_SWJ_SEQUENCE:
    if (len < 2 || resp[1] != DAP_OK) {
      return;
    }
    header = 2; // command and status
    break;
  default:
    return;
  }
  pending_activity |= TX_ACTIVITY;
  if (len > header) {
    pending_activity |= RX_ACTIVITY;
  }
}

static void update_debug_leds(void) {
  static uint32_t last_update;
  static uint8_t lit;
  uint32_t now = millis();
  if (now - last_update >= 50) {
    last_update = now;
    // Give each pulse a dark interval even during sustained traffic.
    lit = pending_activity & ~lit;
    pending_activity = 0;
    digitalWrite(LED_RX, (lit & RX_ACTIVITY) != 0);
    digitalWrite(LED_TX, (lit & TX_ACTIVITY) != 0);
  }
}

/*!
 * @brief Add the CMSIS-DAP interface and re-enumerate.
 *
 * Call dap_init() first. Commands from the host run through
 * dap_host_request(), which applies the idle-cycle and clock policies.
 *
 * @return True if TinyUSB added the interface.
 */
bool Adafruit_USBD_CMSISDAP::begin(void) {
  // Hosts find the probe by "CMSIS-DAP" in the interface string.
  setStringDescriptor(JAYWALK_USB_PRODUCT);
  TinyUSBDevice.setVersion(0x0210);
  if (!TinyUSBDevice.addInterface(*this)) {
    return false;
  }
  // The core starts USB before setup. Reconnect if the host saw it already.
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
  return true;
}

/*!
 * @brief Interface descriptor (Adafruit_USBD_Interface).
 * @param itfnum_deprecated Unused.
 * @param buf Receives the descriptor, or nullptr to query the length.
 * @param bufsize Size of buf.
 * @return Descriptor length, or 0 if buf is too small.
 */
uint16_t
Adafruit_USBD_CMSISDAP::getInterfaceDescriptor(uint8_t itfnum_deprecated,
                                               uint8_t *buf, uint16_t bufsize) {
  (void)itfnum_deprecated;
  if (!buf) {
    return TUD_VENDOR_DESC_LEN;
  }
  uint8_t const itfnum = TinyUSBDevice.allocInterface(1);
  uint8_t const ep_in = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);
  uint8_t const ep_out = TinyUSBDevice.allocEndpoint(TUSB_DIR_OUT);
  uint8_t desc[] = {TUD_VENDOR_DESCRIPTOR(itfnum, _strid, ep_out, ep_in, 64)};
  if (bufsize < sizeof(desc)) {
    return 0;
  }
  memcpy(buf, desc, sizeof(desc));
  dap_usb_set_interface(itfnum);
  return sizeof(desc);
}

/*! @return True once the host has configured the interface. */
bool Adafruit_USBD_CMSISDAP::mounted(void) { return dap_usb_mounted(); }

/*! @brief Run at most one waiting command. Call from loop(). */
void Adafruit_USBD_CMSISDAP::task(void) {
  update_debug_leds(); // Service pulse expiry even when the host is idle.
  if (!mounted()) {
    dap_host_disconnect();
    return;
  }
  uint8_t *req = nullptr;
  int len = dap_usb_get_request(&req);
  if (len < 0 || !dap_usb_tx_ready()) {
    return;
  }
  uint32_t rlen = dap_host_request(req, (uint16_t)len, _resp);
  dap_usb_release_request();
  if (rlen) { // DAP_TransferAbort has no response
    note_debug_activity(_resp, rlen);
    dap_usb_send(_resp, (uint16_t)(rlen > sizeof(_resp) ? sizeof(_resp) : rlen));
  }
  _commands++;
  _last_ms = millis();
}

#endif // USE_TINYUSB
