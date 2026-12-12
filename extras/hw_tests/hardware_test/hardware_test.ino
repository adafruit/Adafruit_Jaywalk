// Adafruit Jaywalk rev A USB, LED, and UART bring-up.
// Keep NeoPixel first so its timing code lands in the first 32 KB of flash.
#include <Adafruit_NeoPixel.h>
#include <Adafruit_DAP.h>
#include <Adafruit_TinyUSB.h>

#ifndef ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2
#error "Select Adafruit Jaywalk with the TinyUF2 upload method."
#endif

Adafruit_NeoPixel pixel(1, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
Adafruit_DAP_CH32 programmer;

uint32_t lastStep = 0;
uint8_t colorStep = 0;
uint32_t passed = 0;
uint32_t failed = 0;
bool bridgeMode = false;

void setup() {
  // PA13/PA14 drive our LEDs; release the MCU's own debug interface.
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pinMode(LED_RX, OUTPUT);
  pinMode(LED_TX, OUTPUT);
  digitalWrite(LED_RX, LOW);
  digitalWrite(LED_TX, LOW);

  // Shared PA3/PB4 SWO/TDO net must never have opposing output drivers.
  pinMode(PIN_DAP_SWO, INPUT);
  pinMode(PIN_DAP_TDO, INPUT);
  pinMode(PIN_DAP_SWDIO, INPUT);
  pinMode(PIN_DAP_SWCLK, INPUT);
  pinMode(PIN_DAP_TDI, INPUT);
  pinMode(PIN_DAP_RESET, INPUT);

  pixel.begin();
  pixel.clear();
  pixel.show();
  Serial.begin(115200);
  Serial1.begin(115200);

  // Visually identify each yellow LED independently, even without USB CDC.
  digitalWrite(LED_RX, HIGH);
  delay(500);
  digitalWrite(LED_RX, LOW);
  digitalWrite(LED_TX, HIGH);
  delay(500);
  digitalWrite(LED_TX, LOW);
}

void loop() {
  if (bridgeMode) {
    if (Serial.available()) {
      digitalWrite(LED_TX, HIGH);
      Serial1.write(Serial.read());
      Serial1.flush();
      digitalWrite(LED_TX, LOW);
    }
    if (Serial1.available() && Serial) {
      digitalWrite(LED_RX, HIGH);
      Serial.write(Serial1.read());
      digitalWrite(LED_RX, LOW);
    }
    return;
  }

  if (Serial.available()) {
    char command = Serial.read();
    if (command == 'b') {
      Serial.print("Bridge: 115200 8N1; RESET to return to loopback.\n\r");
      bridgeMode = true;
      return;
    }
    if (command == 'i' || command == 'p') {
      testCh32Target(command == 'p');
      return;
    }
  }

  if (millis() - lastStep < 1000) {
    return;
  }
  lastStep = millis();
  showNextColor();
  testUartLoopback();
}

void showNextColor() {
  uint32_t colors[] = {
    pixel.Color(32, 0, 0), pixel.Color(0, 32, 0),
    pixel.Color(0, 0, 32), pixel.Color(16, 16, 16), 0
  };
  pixel.setPixelColor(0, colors[colorStep]);
  pixel.show();
  colorStep = (colorStep + 1) % 5;
}

void testUartLoopback() {
  // Every byte value, one at a time: catches stuck bits and avoids RX overflow.
  while (Serial1.available()) {
    Serial1.read();
  }
  bool matched = true;
  digitalWrite(LED_TX, HIGH);
  digitalWrite(LED_RX, LOW);
  for (uint16_t value = 0; value < 256; value++) {
    Serial1.write((uint8_t)value);
    uint32_t started = millis();
    while (!Serial1.available() && millis() - started < 20) {
      yield();
    }
    if (!Serial1.available() || Serial1.read() != value) {
      matched = false;
      break;
    }
  }
  Serial1.flush();
  digitalWrite(LED_TX, LOW);
  digitalWrite(LED_RX, matched ? HIGH : LOW);
  if (matched) {
    passed++;
  } else {
    failed++;
  }
  if (Serial) {
    Serial.print("UART PB6 TX -> PB7 RX, 115200, bytes 00-FF: ");
    Serial.print(matched ? "PASS" : "FAIL (check loopback)");
    Serial.print("; pass=");
    Serial.print(passed);
    Serial.print(" fail=");
    Serial.print(failed);
    Serial.print("; NeoPixel phase=");
    Serial.print((colorStep + 4) % 5);
    Serial.print("; b=bridge i=CH32 ID p=CH32 flash test\n\r");
  }
}

void testCh32Target(bool writeFlash) {
  // Straight-through J1 ribbon to the separately powered Metro CH32V467.
  // SWIO uses PA15 and open-drain target reset uses PA9. SWCLK stays input.
  const uint16_t swio = PIN_DAP_SWDIO;
  const int16_t reset = PIN_DAP_RESET;
  if (!programmer.begin(swio, reset)) {
    Serial.print("CH32 begin failed\n\r");
    return;
  }

  analogReadResolution(12);
  Serial.print("VTREF estimate: ");
  Serial.print(analogRead(PIN_DAP_VTREF) * 6.6f / 4095, 2);
  Serial.print(" V (nominal 3.3 V ADC reference)\n\r");

  uint8_t rounds = writeFlash ? 1 : 10;
  for (uint8_t round = 0; round < rounds; round++) {
    uint32_t id = 0;
    bool ok = programmer.targetConnect() && programmer.select(&id);
    Serial.print("CH32 ID 0x");
    Serial.print(id, HEX);
    Serial.print(" round ");
    Serial.print(round + 1);
    if (ok && (id & 0xffffff0f) != 0x46750002) {
      Serial.print(": FAIL (expected CH32V467RET)\n\r");
      programmer.deselect();
      return;
    }

    if (ok && writeFlash) {
      // Destructive test: erase and verify the 4 KB sector starting at 0x0807F000.
      const uint32_t address = 0x0807f000;
      uint8_t page[256];
      uint32_t started = millis();
      Serial.print("; erasing/programming 0x0807F000..0x0807FFFF\n\r");
      ok = programmer.program_start(address, 4096) != UINT32_MAX;
      for (uint32_t offset = 0; ok && offset < 4096; offset += sizeof(page)) {
        for (uint16_t i = 0; i < sizeof(page); i++) {
          page[i] = (uint8_t)(i ^ (offset >> 8));
        }
        ok = programmer.programFlash(address + offset, page, sizeof(page), true);
      }
      Serial.print("4 KB program + full readback ");
      Serial.print(millis() - started);
      Serial.print(" ms");
    }
    Serial.print(ok ? ": PASS\n\r" : ": FAIL\n\r");
    if (!ok && programmer.error_message) {
      Serial.print(programmer.error_message);
      Serial.print("\n\r");
    }
    programmer.deselect();
    if (!ok) {
      return;
    }
    delay(100);
  }
}
