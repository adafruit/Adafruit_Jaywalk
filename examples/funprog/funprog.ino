// Adafruit Jaywalk funprog for minichlink
//
// Connect a powered 3.3 V CH32V003's PD1/SWIO to SWDIO (PA15, header pin 2)
// and GND to GND. Add a 4.7k pull-up from SWIO to target 3.3 V if absent.
// For a two-wire WCH target, also connect SWCLK (PB3, header pin 4).
// The optional QT UART uses yellow TX and blue RX, crossed to the target.
// Target power is manual. The probe cannot switch it on or off.
//
// With current ch32fun/minichlink, disconnect other funprog probes and run
//   minichlink -C funprog -c u:0x239a8189 -i
// "Found Unknown programmer" is normal until minichlink has a Jaywalk name.
// The next lines should identify funprog 5.40 and the target chip.
// The USB serial port bridges UART at the host's baud rate (8N1, 2400 to 1M).
// A 1200-baud touch reboots Jaywalk into TinyUF2.

#include <Adafruit_TinyUSB.h>
#include "device/usbd_pvt.h"
#include "src/funprog.h"

#ifndef ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2
#error "Select Adafruit Jaywalk with the TinyUF2 upload method."
#endif

// minichlink chooses the shortest report that fits each command batch.
// The feature data starts immediately after the report ID on SET_REPORT.
#define FUNPROG_FEATURE(id, bytes) \
  HID_REPORT_ID(id) HID_USAGE(1), HID_REPORT_COUNT_N(bytes, 2), \
  HID_FEATURE(HID_DATA | HID_VARIABLE | HID_ABSOLUTE)

const uint8_t reportDescriptor[] = {
  HID_USAGE_PAGE_N(0xff00, 2), HID_USAGE(1),
  HID_COLLECTION(HID_COLLECTION_APPLICATION),
    HID_LOGICAL_MIN(0), HID_LOGICAL_MAX_N(255, 2), HID_REPORT_SIZE(8),
    FUNPROG_FEATURE(REPORT_SMALL, 8),
    FUNPROG_FEATURE(REPORT_MEDIUM, 64),
    FUNPROG_FEATURE(REPORT_LARGE, 128),
    FUNPROG_FEATURE(REPORT_LEGACY, 79),
    FUNPROG_FEATURE(REPORT_FULL, 264),
  HID_COLLECTION_END
};

Adafruit_USBD_HID hid(reportDescriptor, sizeof(reportDescriptor));
uint8_t command[MAX_REPORT], response[MAX_REPORT];
uint16_t pending;
uint32_t uartBaud = 115200;
uint32_t lastTX, lastRX;
bool txOn, rxOn;

void setup() {
  TinyUSBDevice.detach();
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pinMode(LED_TX, OUTPUT);
  pinMode(LED_RX, OUTPUT);
  digitalWrite(LED_TX, LOW);
  digitalWrite(LED_RX, LOW);

  TinyUSBDevice.setID(USB_VID, USB_PID);
  TinyUSBDevice.setProductDescriptor("Adafruit Jaywalk funprog");
  Serial.begin(115200);
  Serial1.begin(uartBaud);
  if (!beginProbe() || !hid.begin()) {
    digitalWrite(LED_TX, HIGH);
    digitalWrite(LED_RX, HIGH);
    TinyUSBDevice.attach();
    while (true) delay(100);
  }
  delay(100);
  TinyUSBDevice.attach();
}

void loop() {
  if (pending) {
    digitalWrite(LED_TX, HIGH);
    txOn = true;
    memset(response, 0, sizeof(response));
    response[0] = funprogRun(command + 1, pending, response + 1, MAX_REPLY);
    pending = 0;
    lastTX = millis();
    if (response[0]) {
      digitalWrite(LED_RX, HIGH);
      rxOn = true;
      lastRX = millis();
    }
  }
  serviceUART();
  if (txOn && millis() - lastTX >= 40) {
    digitalWrite(LED_TX, LOW);
    txOn = false;
  }
  if (rxOn && millis() - lastRX >= 40) {
    digitalWrite(LED_RX, LOW);
    rxOn = false;
  }
}

void serviceUART() {
  uint32_t baud = Serial.baud();
  if (baud >= 2400 && baud <= 1000000 && baud != uartBaud) {
    Serial1.end();
    Serial1.begin(baud);
    uartBaud = baud;
  }

  // Limit work per pass so a busy serial terminal cannot starve HID.
  if (Serial.available()) {
    Serial1.write(Serial.read());
    digitalWrite(LED_TX, HIGH);
    txOn = true;
    lastTX = millis();
  }
  if (Serial1.available() && (!Serial.dtr() || Serial.availableForWrite())) {
    int ch = Serial1.read();
    if (Serial.dtr()) Serial.write(ch);
    digitalWrite(LED_RX, HIGH);
    rxOn = true;
    lastRX = millis();
  }
}

// TinyUSB's normal HID buffer is 64 bytes. Only take over the funprog
// feature transfers on EP0. Keep its descriptors, endpoints and CDC intact.
bool featureControl(uint8_t port, uint8_t stage, const tusb_control_request_t *req) {
  uint8_t id = req->wValue;
  if (req->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS ||
      (req->wValue >> 8) != HID_REPORT_TYPE_FEATURE ||
      id < REPORT_SMALL || id > REPORT_FULL) {
    return hidd_control_xfer_cb(port, stage, req);
  }
  if (req->wLength < 2 || req->wLength > MAX_REPORT) return false;

  if (req->bmRequestType == 0x21 && req->bRequest == HID_REQ_CONTROL_SET_REPORT) {
    if (stage == CONTROL_STAGE_SETUP) {
      if (pending) return false;
      memset(command, 0xff, sizeof(command));
      return tud_control_xfer(port, req, command, req->wLength);
    }
    if (command[0] != id) return false;
    if (stage == CONTROL_STAGE_ACK) {
      // Windows HID pads a short SET to the longest declared report with
      // zeros. Zero is a register read, so never execute the padding.
      static const uint16_t payload[] = {8, 64, 128, 79, 264};
      pending = min((uint16_t)(req->wLength - 1), payload[id - REPORT_SMALL]);
    }
    return true;
  }
  if (req->bmRequestType == 0xa1 && req->bRequest == HID_REQ_CONTROL_GET_REPORT) {
    if (stage != CONTROL_STAGE_SETUP) return true;
    // funprog returns the response length in place of the report ID.
    // minichlink polls again on 0xff while a command is in progress.
    static uint8_t busy[MAX_REPORT] = {REPLY_BUSY};
    return tud_control_xfer(port, req, pending ? busy : response, req->wLength);
  }
  return false;
}

void resetProbe(uint8_t port) {
  pending = 0;
  memset(response, 0, sizeof(response));
  funprogReset();
}

extern "C" const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *count) {
  // TinyUSB already initializes and resets the built-in HID driver.
  static const usbd_class_driver_t driver = {
    .name = "funprog",
    .init = []() {},
    .deinit = nullptr,
    .reset = resetProbe,
    .open = hidd_open,
    .control_xfer_cb = featureControl,
    .xfer_cb = hidd_xfer_cb,
    .xfer_isr = nullptr,
    .sof = nullptr,
  };
  *count = 1;
  return &driver;
}
