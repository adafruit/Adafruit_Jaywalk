# WCH-LinkE-compatible firmware for Adafruit Jaywalk

Load [wch_link_probe](wch_link_probe.ino) to program and debug a CH32V407 or
CH32V467 from a PC over single-wire SWIO. Connect Jaywalk's 10-pin ribbon to
the target debug header with pin 1 aligned. Jaywalk uses pin 2 for SWIO (PA15)
and pin 10 for reset (PA9).

Select **Adafruit TinyUSB with USBD** in the board's USB support menu. USB CDC is
disabled because the peripheral cannot accommodate both CDC and the four probe
endpoints. With TinyUF2, double-click RESET to update; 1200-baud touch is not
available in this mode.

## Required TinyUSB version

Install Adafruit TinyUSB Library 3.8.1 or later through Arduino Library
Manager. Its CH32 control-endpoint fixes are already included; no local driver
patch is needed. Older versions, including 3.7.7 and the 3.3.0 copy bundled
with the WCH core, can fail during USB address assignment. Use a clean build
after updating the library. Tested with 3.8.1 and
[3.8.2](https://github.com/adafruit/Adafruit_TinyUSB_Arduino/releases/tag/3.8.2).

Windows 8.1 and later can select the built-in WinUSB driver from the probe's
Microsoft OS 2.0 descriptors, without Zadig or a custom INF. Use a WinUSB-capable
host tool, such as the Windows x64 build of `wlink`. The USB ID remains
`1A86:8010` for host-tool compatibility.

## Hardware check

Power the target separately, connect ground, SWIO and reset, and leave the
probe's power output disconnected. Use a straight-through 10-pin ribbon.

The tested setup is a Jaywalk Rev A at 96 MHz with TinyUF2, a Metro CH32V467
rev A, and Windows x64 `wlink` v0.1.3. The check reads chip ID `0x46750012`,
programs a disposable 4 KB pattern at `0x0807F000`, reads every byte back for
comparison, and resets the target. This overwrites that flash sector; use a
target whose firmware may be erased. A pattern test does not verify a runnable
application, ARM SWD, JTAG or SWO.

The December 10, 2026 retest used unmodified TinyUSB 3.8.2 and NeoPixel 1.15.6
with the probe changes in [Adafruit_DAP #63](https://github.com/adafruit/Adafruit_DAP/pull/63). Automatic WinUSB binding, a
newly changed 4 KB pattern with exact readback, and target reset passed. A cold
USB reconnect returned to green, followed by another exact 4 KB readback and
target reset. That build used 41,684 bytes flash and 4,844 bytes static RAM.
