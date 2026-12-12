// CMSIS-DAP debug probe for Adafruit Jaywalk
//
// Adafruit Jaywalk appears as "Jaywalk UART CMSIS-DAP" in USB debug tools.
// Connect a target to the 10-pin header for SWD or four-wire JTAG.
// On Jaywalk, yellow TX pulses when sending SWD or JTAG transfers. Yellow
// RX pulses when a transfer returns captured data. Both go dark when idle.
// For an ESP32-S3 configured for external JTAG, use Espressif OpenOCD:
//   openocd -f interface/cmsis-dap.cfg -c "transport select jtag" -c "adapter speed 100" -f target/esp32s3.cfg
// Jaywalk uses PA3 for UART SWO when debugging over SWD.
// Its USB serial port supports 1200-baud touch to enter TinyUF2.
//
// The NeoPixel is blue while waiting for the PC, green when ready,
// and flashes white during debug commands.

// Include NeoPixel first: its timing-critical code must stay in the
// CH32V203's fast flash (the first 32 KB).
#include <Adafruit_NeoPixel.h>

#include <Adafruit_Jaywalk.h>

#if !defined(USE_TINYUSB)
#error "Select Tools > USB support > 'Adafruit TinyUSB with USBD'"
#endif

Adafruit_USBD_CMSISDAP usb_dap;
Adafruit_NeoPixel pixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);

void setup() {
  TinyUSBDevice.detach();
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pinMode(LED_RX, OUTPUT);
  pinMode(LED_TX, OUTPUT);
  digitalWrite(LED_RX, LOW);
  digitalWrite(LED_TX, LOW);
  pinMode(PIN_DAP_SWO, INPUT);
  pinMode(PIN_DAP_TDO, INPUT);
  pinMode(PIN_DAP_TDI, INPUT);
  pinMode(PIN_DAP_VTREF, INPUT);
  pixel.begin();
  pixel.setPixelColor(0, pixel.Color(0, 0, 20));
  pixel.show();

  TinyUSBDevice.setManufacturerDescriptor("Adafruit");
  TinyUSBDevice.setID(USB_VID, USB_PID);
  TinyUSBDevice.setProductDescriptor(JAYWALK_USB_PRODUCT);
  TinyUSBDevice.setDeviceVersion(0x0103);

  Serial.begin(115200); // USB serial port
  dap_init(PIN_DAP_SWCLK, PIN_DAP_SWDIO, PIN_DAP_RESET);
  usb_dap.begin(); // adds the CMSIS-DAP interface and re-enumerates
  delay(100);
  TinyUSBDevice.attach();
}

void loop() {
  usb_dap.task();

  // Status LED
  static uint32_t last_led = 0;
  uint32_t now = millis();
  if (now - last_led >= 20) {
    last_led = now;
    bool blink = (now / 40) & 1;
    uint32_t color = pixel.Color(0, 20, 0); // green: ready
    if (!usb_dap.mounted()) {
      color = pixel.Color(0, 0, 20); // blue: waiting for the PC
    } else if (usb_dap.commandCount() &&
               now - usb_dap.lastCommandMillis() < 50) {
      color = blink ? pixel.Color(20, 20, 20) : pixel.Color(0, 20, 0);
    }
    static uint32_t last_color = UINT32_MAX;
    if (color != last_color) {
      last_color = color;
      pixel.setPixelColor(0, color);
      pixel.show();
    }
  }
}
