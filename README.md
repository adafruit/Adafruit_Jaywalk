# Adafruit Jaywalk

Turn an Adafruit Jaywalk into a CMSIS-DAP v2 USB debug probe. OpenOCD can use the 10-pin header for SWD or four-wire JTAG. pyOCD can use SWD and read UART-encoded SWO trace. The 96 MHz TinyUF2 firmware supports nominal 1, 2 and 4 MHz debug clocks.

The CMSIS-DAP firmware appears over USB as **Jaywalk UART CMSIS-DAP** (`239A:8189`). Yellow TX pulses during debug transfers and RX pulses when the target returns data. Opening and closing the USB serial port at 1200 baud enters TinyUF2.

For a CH32V407 or CH32V467 target, load the [WCH-LinkE-compatible probe example](examples/wch_link_probe) to use `wlink` over SWIO. This firmware uses USB ID `1A86:8010`. Double-click RESET to switch firmware again.

## Build and upload

1. Install the [CH32 Community core](https://github.com/ch32-community/arduino_core_ch32#-installation) through Boards Manager for the compiler and upload tools. CI uses release `1.4.261202`. Until a release includes Jaywalk, run this command **from your Arduino sketchbook folder**, then restart the IDE:

   ```sh
   git clone --recurse-submodules --branch add-adafruit-jaywalk https://github.com/ladyada-eagleclaw/arduino_core_ch32.git hardware/ch32-local/ch32v
   ```

2. Install this repository in your Arduino sketchbook's `libraries` folder. Use Library Manager to install the latest **Adafruit DAP library**, **Adafruit TinyUSB Library**, and **Adafruit NeoPixel**. Jaywalk needs the calibrated SWD clock API from [Adafruit_DAP #69](https://github.com/adafruit/Adafruit_DAP/pull/69). Until it appears in a Library Manager release, install that branch in place of the released Adafruit DAP library. The 1200-baud bootloader shortcut requires TinyUSB 3.8.3 or later. The Rev A prototype was tested with TinyUSB 3.8.3 and NeoPixel 1.16.0.
3. Open [cmsis_dap_probe](examples/cmsis_dap_probe/cmsis_dap_probe.ino) for SWD/JTAG or [wch_link_probe](examples/wch_link_probe/wch_link_probe.ino) for WCH-LinkE. Select **Adafruit Jaywalk**. Its defaults select the 96 MHz internal clock, TinyUSB and **TinyUF2 (USB drive)**.
4. With [TinyUF2 for Jaywalk](https://github.com/adafruit/tinyuf2/tree/master/ports/ch32v20x/boards/adafruit_ch32v203_dap) installed, double-click RESET to mount **DAPBOOT**, select that drive as the upload port, and upload the sketch.

From the repository root, the equivalent build is

```sh
arduino-cli compile --library . --fqbn ch32-local:ch32v:adafruit_jaywalk examples/cmsis_dap_probe
```

To flash a CI build, open a successful [Build probe firmware run](https://github.com/adafruit/Adafruit_Jaywalk/actions/workflows/build.yml) for the revision you want. Download and unzip **jaywalk-cmsis-dap-uf2**, double-click RESET and copy the `.uf2` file onto **DAPBOOT**.

## License

Adafruit Jaywalk uses the [BSD 3-Clause License](license.txt). The SWD engine and calibrated clocks come from [Adafruit DAP](https://github.com/adafruit/Adafruit_DAP).
