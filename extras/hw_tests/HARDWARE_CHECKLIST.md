# Adafruit Jaywalk rev A hardware checklist

Record board ID, firmware commit, supply voltage/current, connected target,
scope measurements, and pass/fail for each section. Unchecked means untested.
Use the actual assembled board's markings to confirm connector orientation.
Open [hardware_test.ino](hardware_test/hardware_test.ino), select **Adafruit Jaywalk**,
and upload through TinyUF2. Open the serial monitor at 115200 for the UART loopback
results and the optional CH32 target commands. Use the library's probe examples
for SWD, JTAG, SWO and WCH-LinkE, and separate peripheral sketches for I2C, SPI and ADC.

## Inspection and power

- [ ] Inspect QFN joints, USB-C, connector orientation, diode and LED polarity,
  slide switch, buttons, and all series resistors. Check both PCB sides.
- [ ] Unpowered: check for shorts between GND, USB power, 3.3 V and VOUT.
  Verify ground continuity on every connector and header.
- [ ] Power from USB with a current meter/limited supply. Record idle current,
  USB input, post-diode USB rail, and regulated 3.3 V. Check for hot parts.
  With the bench sketch idle, the headers measured 4.45 V after the diode
  and 3.317 V on both 3.3 V and VOUT with the switch set to 3.3 V.
- [ ] Scope 3.3 V during startup, USB enumeration, and LED changes. Record
  ripple and minimum voltage; no resets or supply collapse are acceptable.
- [ ] With external loads disconnected, test both VOUT switch positions.
  Expect regulated 3.3 V or USB voltage minus the Schottky drop, not exact 5.0 V.
  Confirm QT pin 2 and the VOUT header agree; signal-high voltage stays 3.3 V.
- [ ] In each power position, add a modest known load, then increase only
  within the USB source, regulator thermal and diode limits. Record voltage,
  current and temperature. Establish an actual usable rating before publishing.
- [ ] With power removed, check diode orientation and reverse isolation.
  Do not connect two active supplies to VOUT. Target-powered tests below must
  leave the probe's VOUT disconnected.

## USB, buttons and recovery

- [x] BOOT held across RESET enumerated the WCH ROM bootloader (4348:55E0).
  Releasing BOOT and resetting restored the bench application.
- [ ] Identify the MCU with the uploader, program the test image, and verify
  its contents using the uploader's verify operation/result.
- [ ] Release BOOT and reset: the application enumerates as USB CDC and starts
  the LED sequence without opening a serial monitor.
- [ ] Repeat reset, unplug/replug, and USB-C cable reversal. Check CDC traffic
  using a direct port and a hub. No enumeration failures or unexpected resets.
- [ ] In an input-only button test, PB8 follows BOOT and returns low on release.
  Confirm RESET restarts the application and remains usable after LED setup.
  The BOOT header measured 0 V released and 3.303 V asserted, but the sketch
  read PB8 low in both states. As an output, PB8 drove the header to 3.30 V
  and the board's pulldown returned it to 0 V on release.
- [ ] Repeat BOOT+RESET recovery after application programming. The ROM uploader
  uses the official WCH driver. Installed TinyUF2 supports ordinary drag-and-drop
  updates with the built-in Windows mass-storage driver.
- [x] Double-click RESET entered DAPBOOT. After upload, all 115 UF2 payload
  blocks in CURRENT.UF2 matched the built image. The application USB serial
  stayed the same across reflashes and ROM recovery.
- [x] Opening the bench application's CDC port at 1200 baud with DTR and then
  closing it mounted DAPBOOT.

## LEDs

- [ ] Startup flashes RX alone, then TX alone, matching silkscreen labels.
- [ ] NeoPixel shows red, green, blue, white, off in that order, with no random
  flicker. Check repeatability after resets and USB power cycles.
- [ ] Scope PB1 at the NeoPixel DIN: approximately 1.25 us bit period (800 kHz),
  distinct short/long high pulses, and at least 200 us reset-low between frames.
  Check clean edges and actual LED supply voltage. Repeat at the lowest
  intended supply condition; this assembled LED is operated at 3.3 V.
- [ ] Check RX/TX independent control and traffic indication. The short TX
  burst during loopback may be easier to see on the scope than by eye.

## UART and QT power

- [ ] Local loopback: QT yellow TX to blue RX, red/black unconnected. Require
  repeated PASS for all 256 byte values at 115200, with no new failures.
- [x] Remove loopback. Attach a known 3.3 V dev-board UART with crossed TX/RX
  and common ground. Send `b` over USB and compare traffic in both directions.
  Test binary data and sustained traffic, not just printable characters.
  On 2026-12-13 the Metro RP2040 echoed all 256 byte values at 115200 8N1
  with its RX/TX switch to the right. An 8,192-byte round trip matched exactly
  in 5.39 seconds.
- [x] PB6 TX idled at 3.315 V. Routing TX to PA0/TIM2_CH1 measured 8.68 µs
  per bit and 86.77 µs per 8N1 frame at 115200 baud using 55, 00 and FF hex.
- [ ] Scope PB6 TX and compare the RX waveform at the MCU and the connector.
  Keep 5 V test signals off SWO and ADC pins.
- [x] The 5 V Nano's D1/TX measured 4.58 V at Jaywalk PB7/RX. At 115200 8N1,
  Jaywalk captured every reply byte in four read-only AVRDUDE sessions, matching
  the Nano USB port's receive log. The Nano's USB-UART also received Jaywalk's
  20-byte identification string at 3.3 V.
- [x] Metro RP2040, 2026-12-13. All 256 byte values echoed in order at 9600,
  115200 and 1,000,000 baud (8N1). At 1 Mbaud the polling test sketch received
  8 of 15 bytes in the Metro's identification burst. The DMA bridge received
  all 15 on the same wiring and echoed all 256 byte values exactly.
- [x] DMA bridge with PB6 looped to PB7 on the header. Binary bursts matched
  byte for byte for 512 bytes at 9600, 4,096 at 115200 and 8,192 at 1 Mbaud.
  Jaywalk TX to the Nano USB port also passed at each rate. The reverse path
  lost bytes. The Nano USB port's own D0-to-D1 fixture loopback returned no
  bytes at 115200.
- [x] With the TMP119 connected, its VIN measured 3.27 V in the 3.3 V position
  and 4.82 V in the USB/5 V position. Power was removed between settings.

## I2C

- [x] Use a separate Wire sketch (UART disabled). Attach a known QT sensor,
  read its device ID and measurements at 100 kHz and 400 kHz.
  At 3.3 V the TMP119 returned ID `0x2117` and about 21 °C at both settings.
  SCL measured 100.7 kHz and 460.9 kHz respectively with the stock BSP.
- [ ] Confirm PB6=SCL and PB7=SDA and fit/use known pullups; the probe has no
  onboard I2C pullups. Scope idle voltage, ACKs, rise time and low level.
  At 5 V and 100 kHz, median 30–70% rise times were 331 ns on SDA and 290 ns on SCL.
- [x] Test the 5 V VOUT position only with a compatible sensor/breakout and
  suitable pullup arrangement; VOUT selection does not provide level shifting.
  At 4.82 V, the stock 400 kHz setting reported arbitration loss and left the
  controller busy with both wires high. Restarting Wire restored 100 kHz reads.
  With the 48 MHz peripheral clock, fast-mode 2:1 and CCR = 40, the TMP119
  returned ID `0x2117` and about 20 °C at both rates. SCL measured 100.7 kHz
  and 403.2 kHz. The fast-mode change was in the bench sketch.
  After a USB power cycle at 5 V, 191 reads at 100 kHz and 340 at the corrected
  400 kHz setting passed with zero errors and no bus recovery.

## Debug connectors and target voltage

- [ ] Unpowered continuity: J1 pin 2 to PA15 through 100 ohms; pin 4 to PB3
  through 100 ohms; pin 8 to PB5; pin 10 to PA9 through 100 ohms. Pins 3/5/9
  are GND and pin 7 is unconnected. Verify J3 1=clock, 2=GND, 3=data.
- [ ] Verify J1 pin 6 connects to both PA3 and PB4. Keep both as inputs during
  SWO/TDO reception. Never drive one against the other or feed this net 5 V.
- [ ] Apply known VTREF values to J1 pin 1 with common ground: 0, 1.8, 3.3,
  and 5 V. Measure PA2 at approximately 0, 0.9, 1.65 and 2.5 V; compare ADC
  readings with the meter and account for resistor/reference tolerances.
- [x] Original Raspberry Pi Pico (RP2040), Rev A bench test, 2026-12-13.
  Stock OpenOCD selected, halted, and resumed both Cortex-M0+ cores independently
  at 1 MHz with hand-wired SWD and at 2 and 4 MHz with the SWD cable.
  Firmware: [Jaywalk ee41181](https://github.com/adafruit/Adafruit_Jaywalk/commit/ee411814a9a80c9a2b5c5beae6e40e894cf46357)
  with [Adafruit DAP dad8c10](https://github.com/adafruit/Adafruit_DAP/commit/dad8c1014cc13952c9e83344a0cf3276da9aae01).
- [x] Metro RP2040, 2026-12-13. OpenOCD programmed and verified the 70,944-byte
  Blink image over SWD at 4 MHz. After reset, the red D13 LED blinked one second
  on and one second off.
- [ ] With a known 3.3 V SWD target dev board, read its ID, halt/resume, erase,
  program a disposable test image and verify it. Check both J1 and J3, one
  target at a time. Record maximum reliable clock rate and cable length.
- [ ] Scope SWCLK and bidirectional SWDIO at the target. Check turnaround,
  edges and voltage levels. GPIO inputs being 5 V tolerant does not establish
  full 5 V target compatibility; this probe drives only 3.3 V.
- [ ] Drive PA9 target-reset as open drain: verify low at target, release to
  the target's pullup, and successful connect-under-reset with a suitable target.
  With the Nano jumper on row 30, the row measured 4.59 V released and
  4.54 V when Jaywalk asserted reset. The PA9 reset path is still unverified.
- [ ] JTAG-capable target: read IDCODE, scan the chain, halt/resume and program
  using TCK/PB3, TMS/PA15, TDI/PB5 and TDO/PB4. Compare against a known probe.
- [ ] SWO-capable target: generate a known trace pattern and receive it via
  PA3 (UART receive) or the intended capture implementation. Scope the signal;
  compare expected content and establish the supported baud/rate.
- [ ] Connect a separately powered Metro CH32V467RET with a straight-through
  10-pin ribbon (match pin 1). Send `i` and check that all ten SWIO chip-ID reads pass.
- [ ] On a disposable CH32V467RET target, send `p`. This erases and overwrites
  `0x0807F000..0x0807FFFF`. Require PASS for the 4 KiB write and readback.
- [ ] Verify LinkE USB programming with a host tool: identify the CH32 target,
  program a disposable flash pattern, read it back, compare, and reset.
- [ ] Install and run a complete CH32 target application.

## Headers, SPI and ADC

- [x] JP1 pins 1–10 (rows 60 down to 51) matched the board file in order:
  post-diode USB (4.47 V), GND, 3.3 V (3.31 V), VOUT (3.30 V in the 3.3 V
  position), PA7, PA6, PA5, PA4, PA1 and PA0.
- [x] JP2 pins 1–9 (rows 21–29) matched BOOT/PB8, probe RESET, GND, PB7,
  PB6, PB5, shared PA3/PB4, PB3 and PA15. Double-pulsing row 22 entered
  DAPBOOT. Each ground pin independently pulled a weakly biased PA0 low.
- [x] Across both headers, driving one signal row high at a time raised only
  its assigned GPIO inputs. PA3 and PB4 both responded on row 27. All 13
  GPIOs drove their assigned rows to approximately 0 and 3.31 V individually.
- [ ] JP2 pin 10 (row 30), PA9 target-reset, still needs a passing reset test.
  In the board file JP2 pin 10 is on the connector side of R3. Pins 8 and 9
  are on the MCU side of R12 and R11 respectively.
- [x] SPI1 mode 0 loopback, PA7/MOSI to PA6/MISO (Jumperless rows 56 and 55).
  All 8,192 bytes matched at each setting. Requests for 1 and 4 MHz produced
  750 kHz and 3 MHz SCK. Routing PA5/SCK (row 54) to PA0/TIM2_CH1 (row 51)
  gave 128 and 32 ticks between rising edges on a 96 MHz timer. Disconnecting
  that route gave zero captures.
- [x] Adafruit SPI flash breakout, mode 0. With CS on PA4, command `0x9F`
  returned `EF 40 15` when selected and `FF FF FF` with CS held high and
  MISO pulled up. All 64 deselect/reselect cycles passed at each of the two
  SCK rates above. The breakout's 3 V pin measured 3.31 V.
- [x] Classic Nano AVR ISP signature. Jaywalk drove MOSI on PB6 and SCK on
  PB3 and read MISO on the 5 V-tolerant PB7. Jumperless pulsed the socket's
  reset with SCK low. All three sessions returned programming-enable echo
  `53` and ATmega328P signature `1E 95 0F`. The query only read the ID.
- [x] All six JP1 ADC inputs (PA0, PA1, PA4–PA7) passed individually at
  measured inputs near 0, 1.63 and 2.96 V. With a 3.317 V reference, the
  largest difference from the Jumperless reading was 15 mV across 18 points.
- [x] PA3 on JP2 pin 7 also passed as an ADC input with PB4 released.
  At 0.00, 1.47, 2.69 and 3.30 V the readings were 18, 1833, 3334 and
  4095 counts. The largest difference from Jumperless was 15 mV.
- [x] PB7, PB6, PB5, PA3, PB4, PB3 and PA15 each read low and high and drove
  approximately 0 and 3.31 V at the header. PA3 and PB4 share row 27; only
  one was driven at a time.
- [ ] Run USB traffic, UART loopback and LED cycling together for a sustained
  soak, then power-cycle and repeat. Log error counts and measured temperatures.
  The 115200-baud header loopback transferred 1,048,576 bytes in 230 seconds
  with zero mismatches while the firmware cycled the LEDs. After a reset and
  reflash, another 16,384 bytes matched. Cold-power and thermal checks remain.
