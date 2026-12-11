# Adafruit Jaywalk

Turn an Adafruit Jaywalk into a CMSIS-DAP v2 USB debug probe. OpenOCD can use the 10-pin header for SWD or four-wire JTAG. pyOCD can use SWD and read UART-encoded SWO trace. The 96 MHz TinyUF2 firmware supports nominal 1, 2 and 4 MHz debug clocks.

The probe appears over USB as **Jaywalk UART CMSIS-DAP** (`239A:8189`). Yellow TX pulses during debug transfers and RX pulses when the target returns data. The CMSIS-DAP example also builds for the QT Py CH32V203, where it offers SWD and a USB-to-UART bridge. On Jaywalk, opening and closing the serial port at 1200 baud enters TinyUF2.

## Build and upload

1. Install the [CH32 Community core](https://github.com/ch32-community/arduino_core_ch32#-installation) through Boards Manager for the compiler and upload tools. CI uses release `1.4.261202`. Until a release includes Jaywalk, run this command **from your Arduino sketchbook folder**, then restart the IDE:

   ```sh
   git clone --recurse-submodules --branch add-adafruit-jaywalk https://github.com/ladyada-eagleclaw/arduino_core_ch32.git hardware/ch32-local/ch32v
   ```

2. Install this repository in your Arduino sketchbook's `libraries` folder. In Library Manager, install **Adafruit TinyUSB Library** (3.8.3 or newer) and **Adafruit NeoPixel**. The Rev A prototype was tested with TinyUSB 3.8.3 and NeoPixel 1.16.0. CI builds with the latest published releases of both. If Library Manager is behind, use **Sketch > Include Library > Add .ZIP Library** with the source ZIP from the [TinyUSB release](https://github.com/adafruit/Adafruit_TinyUSB_Arduino/releases/latest) or [NeoPixel release](https://github.com/adafruit/Adafruit_NeoPixel/releases/latest).
3. Open [cmsis_dap_probe](examples/cmsis_dap_probe/cmsis_dap_probe.ino). Select **Adafruit Jaywalk**. Its defaults select the 96 MHz internal clock, TinyUSB and **TinyUF2 (USB drive)**.
4. With [TinyUF2 for Jaywalk](https://github.com/adafruit/tinyuf2/tree/master/ports/ch32v20x/boards/adafruit_ch32v203_dap) installed, double-click RESET to mount **DAPBOOT**, select that drive as the upload port, and upload the sketch.

From the repository root, the equivalent build is

```sh
arduino-cli compile --library . --fqbn ch32-local:ch32v:adafruit_jaywalk examples/cmsis_dap_probe
```

To flash a CI build, open a successful [Build probe firmware run](https://github.com/adafruit/Adafruit_Jaywalk/actions/workflows/build.yml) for the revision you want. Download and unzip **jaywalk-cmsis-dap-uf2**, double-click RESET and copy the `.uf2` file onto **DAPBOOT**.

## License

Adafruit Jaywalk and its bundled Free-DAP-derived engine use the [BSD 3-Clause License](license.txt). The probe firmware and engine were brought over from [Adafruit_DAP #66](https://github.com/adafruit/Adafruit_DAP/pull/66).
