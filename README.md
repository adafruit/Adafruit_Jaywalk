# Adafruit Jaywalk

Turn an Adafruit Jaywalk into a CMSIS-DAP v2 USB debug probe. OpenOCD can use the 10-pin header for SWD or four-wire JTAG. pyOCD can use SWD and read UART-encoded SWO trace. The 96 MHz TinyUF2 firmware supports nominal 1, 2 and 4 MHz debug clocks.

The CMSIS-DAP firmware appears over USB as **Jaywalk UART CMSIS-DAP** (`239A:8189`). Yellow TX pulses during debug transfers and RX pulses when the target returns data. Opening and closing the USB serial port at 1200 baud enters TinyUF2.

For a 3.3 V CH32V003, try [funprog](examples/funprog/funprog.ino) with [minichlink](https://github.com/cnlohr/ch32fun/tree/master/minichlink). Connect PD1 to SWDIO, share ground and add a 4.7 kΩ pull-up to 3.3 V if the board lacks one. The QT connector remains available for UART.

For a CH32V407 or CH32V467 target, load the [WCH-LinkE-compatible probe example](examples/wch_link_probe) to use `wlink` over SWIO. This firmware uses USB ID `1A86:8010`. Double-click RESET to switch firmware again.

For a supported STM32F4 target, load the [drag-and-drop programmer](examples/dragdrop_programmer). Connect the target to the 10-pin header and copy its firmware `.bin` to the **JAYWALK** drive. Read `DETAILS.TXT` for the programming result. The USB serial port bridges the QT connector. This example was adapted from [Liz's original QT Py programmer](https://github.com/adafruit/Adafruit_DAP/pull/54).

To stream a firmware image to a CH32V407 or CH32V467, load [flash_from_serial](examples/flash_from_serial) and run its Python uploader on the PC. The sketch programs the target over the same 10-pin ribbon.

## Build and upload

1. Install the latest [CH32 Community core](https://github.com/ch32-community/arduino_core_ch32#-installation) through Boards Manager. If **Adafruit Jaywalk** is missing, run this command **from your Arduino sketchbook folder**, then restart the IDE:

   ```sh
   git clone --recurse-submodules --branch add-adafruit-jaywalk https://github.com/ladyada-eagleclaw/arduino_core_ch32.git hardware/ch32-local/ch32v
   ```

2. Install this repository in your Arduino sketchbook's `libraries` folder. Use Library Manager to install **Adafruit DAP library** (1.10.0 or later), **Adafruit TinyUSB Library** (3.8.3 or later) and **Adafruit NeoPixel**. The Rev A prototype was tested with TinyUSB 3.8.3 and NeoPixel 1.16.0.
3. Open the sketch for the function you want and select **Adafruit Jaywalk**. Its defaults select the 96 MHz internal clock, TinyUSB and **TinyUF2 (USB drive)**.
4. With [TinyUF2 for Jaywalk](https://github.com/adafruit/tinyuf2/tree/master/ports/ch32v20x/boards/adafruit_ch32v203_dap) installed, double-click RESET to mount **DAPBOOT**, select that drive as the upload port, and upload the sketch.

From the repository root, build the CMSIS-DAP example with the Boards Manager core (use `ch32-local` in place of `ch32-community` for the sketchbook checkout).

```sh
arduino-cli compile --library . --fqbn ch32-community:ch32v:adafruit_jaywalk examples/cmsis_dap_probe
```

To flash a CI build, open a successful [Build probe firmware run](https://github.com/adafruit/Adafruit_Jaywalk/actions/workflows/build.yml) for the revision you want. Download and unzip **jaywalk-cmsis-dap-uf2**, double-click RESET and copy the `.uf2` file onto **DAPBOOT**.

## License

Adafruit Jaywalk uses the [BSD 3-Clause License](license.txt). The SWD engine and calibrated clocks come from [Adafruit DAP](https://github.com/adafruit/Adafruit_DAP).
