// SPDX-License-Identifier: MIT
// WCH two-wire framing adapted from cnlohr/ch570funprog, see LICENSE.ch570funprog.txt.
// https://github.com/cnlohr/ch570funprog/blob/4cbba4706a75d6b25a9334ba4f43b3350e450b03/firmware/bitbang_rvswdio_ch57x.h
#include <Arduino.h>
#include <Adafruit_DAP.h>
#include "funprog.h"

static Adafruit_DAP_CH32 swio;

bool beginProbe() {
  return swio.begin(PIN_DAP_SWDIO, PIN_DAP_RESET);
}

void probePins(int mode) {
  pinMode(PIN_DAP_SWCLK, INPUT);
  pinMode(PIN_DAP_SWDIO, INPUT);
  if (mode == MODE_RVSWD) {
    digitalWrite(PIN_DAP_SWCLK, HIGH);
    pinMode(PIN_DAP_SWCLK, OUTPUT);
    digitalWrite(PIN_DAP_SWDIO, HIGH);
    pinMode(PIN_DAP_SWDIO, OUTPUT);
  }
}

void probeDelay(uint16_t us) {
  delayMicroseconds(us);
}

// WCH RVSWD uses a start edge with clock high, MSB-first data and even parity.
// SWIO uses the separate timer-based transport in Adafruit DAP.
static void sendBit(bool bit) {
  digitalWrite(PIN_DAP_SWCLK, LOW);
  digitalWrite(PIN_DAP_SWDIO, bit);
  delayMicroseconds(1);
  digitalWrite(PIN_DAP_SWCLK, HIGH);
  delayMicroseconds(1);
}

static bool readBit() {
  digitalWrite(PIN_DAP_SWCLK, LOW);
  delayMicroseconds(1);
  bool bit = digitalRead(PIN_DAP_SWDIO);
  digitalWrite(PIN_DAP_SWCLK, HIGH);
  delayMicroseconds(1);
  return bit;
}

static void turnaround(bool dataPhase) {
  pinMode(PIN_DAP_SWDIO, INPUT);
  for (int i = 0; i < 3; i++) {
    readBit();
  }
  digitalWrite(PIN_DAP_SWCLK, LOW);
  digitalWrite(PIN_DAP_SWDIO, dataPhase);
  pinMode(PIN_DAP_SWDIO, OUTPUT);
  sendBit(dataPhase);
  sendBit(false);
}

static int rvswdTransfer(uint8_t reg, uint32_t *value, bool write) {
  digitalWrite(PIN_DAP_SWDIO, LOW);
  delayMicroseconds(1);
  bool parity = write;
  for (int i = 6; i >= 0; i--) {
    bool bit = (reg >> i) & 1;
    sendBit(bit);
    parity ^= bit;
  }
  sendBit(write);
  sendBit(parity);
  turnaround(false);

  int status = 0;
  parity = false;
  if (write) {
    for (int i = 31; i >= 0; i--) {
      bool bit = (*value >> i) & 1;
      sendBit(bit);
      parity ^= bit;
    }
    sendBit(parity);
  } else {
    pinMode(PIN_DAP_SWDIO, INPUT);
    uint32_t data = 0;
    for (int i = 0; i < 32; i++) {
      bool bit = readBit();
      data = (data << 1) | bit;
      parity ^= bit;
    }
    if (readBit() == parity) {
      *value = data;
    } else {
      status = -1;
    }
  }

  turnaround(true);
  // Stop with data rising while clock is high.
  sendBit(false);
  digitalWrite(PIN_DAP_SWDIO, HIGH);
  delayMicroseconds(2);
  return status;
}

int probeTransfer(int mode, uint8_t reg, uint32_t *value, int write) {
  if (mode == MODE_RVSWD) {
    return rvswdTransfer(reg, value, write);
  }
  if (mode != MODE_SWIO) {
    return -1;
  }
  if (write) {
    swio.writeDebugRegister(reg, *value);
    return 0;
  }
  // Reading DATA0 can advance the target's address. Never re-read for confirmation.
  return swio.readDebugRegisterOnce(reg, *value) ? 0 : -1;
}
