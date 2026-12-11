# Adafruit Jaywalk

Turn an Adafruit Jaywalk into a CMSIS-DAP v2 USB debug probe. OpenOCD can use the 10-pin header for SWD or four-wire JTAG. pyOCD can use SWD and read UART-encoded SWO trace. The 96 MHz TinyUF2 firmware supports nominal 1, 2 and 4 MHz debug clocks.

The probe appears over USB as **Jaywalk UART CMSIS-DAP** (`239A:8189`). Yellow TX pulses during debug transfers and RX pulses when the target returns data. The CMSIS-DAP example also builds for the QT Py CH32V203, where it offers SWD and a USB-to-UART bridge. On Jaywalk, the serial port supports 1200-baud bootloader entry.

## Build and upload

1. Install the CH32 Community Arduino core. The tested core is `ch32-community:ch32v@1.3.261109`. Add the Jaywalk board profile to that core using the [board installation instructions](https://github.com/ladyada-eagleclaw/Adafruit_Arduino_Tester_Code/tree/b3112448f4f3a4873d080d464935a22faba5fd50/DevBoards/CH32V203_DAP_UART#build-and-upload).
2. Install this repository in your Arduino sketchbook's `libraries` folder, along with **Adafruit NeoPixel** and **Adafruit TinyUSB Library**. CI uses NeoPixel 1.16.0 and the [CH32-capable TinyUSB revision](https://github.com/adafruit/Adafruit_TinyUSB_Arduino/commit/21f1a383075345451d5dd911247ade1deade8021).
3. Open [cmsis_dap_probe](examples/cmsis_dap_probe/cmsis_dap_probe.ino). Select **CH32V20x**, **Adafruit Jaywalk (TinyUF2)**, the **96 MHz internal clock**, and **Adafruit TinyUSB with USBD**.
4. With TinyUF2 installed, double-click RESET to mount **DAPBOOT**, select that drive as the upload port, and upload the sketch.

From the repository root, the equivalent build is

```sh
arduino-cli compile --library . --fqbn ch32-community:ch32v:CH32V20x_EVT:pnum=CH32V203G6_ADAFRUIT_DAP_UF2,usb=tinyusb_usbd,upload_method=uf2Method,clock=96MHz_HSI examples/cmsis_dap_probe
```

The probe firmware and Free-DAP-derived engine were brought over from [Adafruit_DAP #66](https://github.com/adafruit/Adafruit_DAP/pull/66). The library includes the engine it builds against. See the [license](license.txt) for attribution and redistribution terms.
