// Drag-and-drop programmer for Adafruit Jaywalk, adapted from Liz's QT Py sketch.
//
// Connect a supported STM32F4 target to the 10-pin debug header. Copy its .bin
// file onto the JAYWALK drive to program it over SWD and restart the target.
// DETAILS.TXT shows the detected target and result. FAIL.TXT records errors.
// The USB serial port bridges the QT connector's TX (PB6) and RX (PB7).
//
// NeoPixel: blue while waiting for USB, green when ready, yellow while
// programming, red after an error and purple during UART traffic.

#include <Adafruit_NeoPixel.h>

#include <Adafruit_DAP.h>
#include <Adafruit_TinyUSB.h>

#include "src/Adafruit_CDC_UART_Bridge.h"
#include "src/Adafruit_USBD_DragDrop.h"

#if !defined(PIN_DAP_SWCLK) || !defined(PIN_DAP_SWDIO) || !defined(PIN_DAP_RESET)
#error "Select Adafruit Jaywalk in the Arduino board menu."
#endif
#if !defined(CFG_TUD_WCH_USBIP_FSDEV) || !CFG_TUD_WCH_USBIP_FSDEV
#error "Select Tools > USB support > 'Adafruit TinyUSB with USBD'"
#endif

Adafruit_DAP_STM32 dap;
Adafruit_USBD_DragDrop drive;
Adafruit_CDC_UART_Bridge bridge;
Adafruit_NeoPixel pixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

static bool drive_ok = false;

void setup() {
  TinyUSBDevice.detach();
  // Release PA15 and PB3 from the probe MCU's own debug port.
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pixel.begin();
  pixel.setPixelColor(0, pixel.Color(0, 0, 20));
  pixel.show();

  TinyUSBDevice.setManufacturerDescriptor("Adafruit");
  TinyUSBDevice.setProductDescriptor("Adafruit Jaywalk Drag-and-Drop");

  Serial.begin(115200); // USB serial port: carries the target's UART
  bridge.begin(Serial); // UART starts at 115200 8N1, then follows the PC

  // Errors are recorded and shown on the drive (FAIL.TXT), not fatal
  dap.begin(PIN_DAP_SWCLK, PIN_DAP_SWDIO, PIN_DAP_RESET, dragdrop_dap_error);
  drive_ok = drive.begin(&dap); // identifies the target, adds the drive
  delay(100);
  TinyUSBDevice.attach();
}

void loop() {
  bridge.task();
  drive.task();

  // Status LED, updated at most every 20 ms
  static uint32_t last_led = 0;
  uint32_t now = millis();
  if (now - last_led >= 20) {
    last_led = now;
    bool blink = (now / 40) & 1;
    uint32_t color = pixel.Color(0, 20, 0); // green: ready / last drop OK
    if (!drive_ok) {
      color = blink ? pixel.Color(20, 0, 0) : 0; // drive could not start
    } else if (drive.programming()) {
      color = pixel.Color(20, 15, 0); // yellow: programming
    } else if (!TinyUSBDevice.mounted()) {
      color = pixel.Color(0, 0, 20); // blue: waiting for the PC
    } else if (drive.lastResult() == DragDropEngine::FAILED) {
      color = pixel.Color(20, 0, 0); // red: last drop failed
    } else if ((bridge.bytesToTarget() || bridge.bytesFromTarget()) &&
               now - bridge.lastActivityMillis() < 50) {
      color = blink ? pixel.Color(15, 0, 20) : pixel.Color(0, 20, 0);
    }
    static uint32_t last_color = UINT32_MAX;
    if (color != last_color) {
      last_color = color;
      pixel.setPixelColor(0, color);
      pixel.show();
    }
  }
}
