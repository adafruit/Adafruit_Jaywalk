// Adafruit Jaywalk SerialUPDI programmer for 3.3 V AVR targets
//
// QT yellow to UPDI and black to GND. Leave blue disconnected.
// To power the target from Jaywalk, select 3.3 V and connect red to VIN.
// On a seesaw board, use the UPDI pad, not its I2C socket. No diode needed.
// Use a target with UPDI enabled. This sketch does not generate high voltage.
//
// Read the signature with AVRDUDE 8, replacing PORT with Jaywalk's USB port:
//   avrdude -c serialupdi -p t1616 -P PORT -b 38400 -n
// Keep the Serial Monitor closed. USB serial carries binary data and echoes.
// The AVR synchronizes to each 0x55, so USB can use AVRDUDE's default 115200
// while the single wire stays at 38400 baud. TX and RX show each direction.

#include <Adafruit_TinyUSB.h>

const uint32_t LED_TIME_MS = 40;
const uint32_t TIMER_HZ = 12000000;
const uint32_t UPDI_BAUD = 38400;
const uint16_t BIT_TICKS = (TIMER_HZ + UPDI_BAUD / 2) / UPDI_BAUD;
const uint16_t WIRE_PIN = GPIO_Pin_6;
uint32_t lastTX, lastRX;
bool txOn, rxOn;

void setup() {
  Serial.begin(115200);
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOB, ENABLE);
  // Free PA13 and PA14 for the two yellow LEDs.
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pinMode(LED_TX, OUTPUT);
  pinMode(LED_RX, OUTPUT);
  digitalWrite(LED_TX, LOW);
  digitalWrite(LED_RX, LOW);

  // Only pull PB6 low or release it. The AVR supplies the pull-up.
  GPIO_SetBits(GPIOB, WIRE_PIN);
  GPIO_InitTypeDef pin = {};
  pin.GPIO_Pin = WIRE_PIN;
  pin.GPIO_Speed = GPIO_Speed_10MHz;
  pin.GPIO_Mode = GPIO_Mode_Out_OD;
  GPIO_Init(GPIOB, &pin);

  // A free-running timer gives the same bit period across counter wraps.
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
  TIM_TimeBaseInitTypeDef timer = {};
  timer.TIM_Prescaler = F_CPU / TIMER_HZ - 1;
  timer.TIM_Period = 65535;
  TIM_TimeBaseInit(TIM2, &timer);
  TIM_Cmd(TIM2, ENABLE);
}

void loop() {
  updateLEDs();
  // AVRDUDE may leave DTR low. Use TinyUSB's FIFOs directly.
  if (!tud_cdc_available() || !tud_cdc_write_available()) {
    return;
  }
  uint32_t baud = Serial.baud();
  uint8_t command[64];
  size_t count = tud_cdc_read(command, sizeof(command));
  if (count == 0) {
    return;
  }

  if (baud != 300 && baud < 9600) {
    return;
  }
  digitalWrite(LED_TX, HIGH);
  txOn = true;
  lastTX = millis();
  uint8_t reply[512];
  size_t received = 0;
  if (baud == 300) {
    // AVRDUDE uses slow zero frames to recover with a double BREAK.
    if (count != 1 || command[0] != 0) {
      return;
    }
    GPIOB->BCR = WIRE_PIN;
    delay(30);
    GPIOB->BSHR = WIRE_PIN;
    delay(4);
  } else {
    for (size_t i = 0; i < count; i++) {
      sendByte(command[i]);
    }
    received = receiveBytes(reply, sizeof(reply));
  }
  if (received) {
    lastRX = millis();
    rxOn = true;
    digitalWrite(LED_RX, HIGH);
  }
  // SerialUPDI adapters echo host bytes before forwarding the AVR reply.
  forwardBytes(command, count);
  forwardBytes(reply, received);
}

void forwardBytes(const uint8_t *data, size_t length) {
  uint32_t started = millis();
  while (length && millis() - started < 100) {
    size_t sent = tud_cdc_write(data, length);
    tud_cdc_write_flush();
    data += sent;
    length -= sent;
    if (!sent) {
      yield();
    }
  }
}

// Keep the bit loops in fast flash. All frames are 8E2, LSB first.
__attribute__((section(".text"), noinline))
void sendByte(uint8_t data) {
  // Start bit 0, eight data bits, one even parity bit and two stop bits.
  uint16_t frame = (data << 1) | (__builtin_parity(data) << 9) | 0xC00;
  noInterrupts();
  uint16_t edge = TIM2->CNT;
  for (int bit = 0; bit < 12; bit++) {
    if (frame & 1) {
      GPIOB->BSHR = WIRE_PIN;
    } else {
      GPIOB->BCR = WIRE_PIN;
    }
    frame >>= 1;
    edge += BIT_TICKS;
    while ((int16_t)(TIM2->CNT - edge) < 0) {}
  }
  interrupts();
}

__attribute__((section(".text"), noinline))
size_t receiveBytes(uint8_t *data, size_t capacity) {
  size_t count = 0;
  while (count < capacity) {
    // CTRLA.GTVAL defaults to 128 idle bits before the first response.
    uint16_t waitTicks = 12 * BIT_TICKS;
    if (count == 0) {
      waitTicks = 160 * BIT_TICKS;
    }
    uint16_t start = TIM2->CNT;
    while (GPIOB->INDR & WIRE_PIN) {
      if ((uint16_t)(TIM2->CNT - start) > waitTicks) {
        return count;
      }
    }
    noInterrupts();
    uint16_t sample = TIM2->CNT + BIT_TICKS + BIT_TICKS / 2;
    uint16_t frame = 0;
    for (int bit = 0; bit < 10; bit++) {
      while ((int16_t)(TIM2->CNT - sample) < 0) {}
      if (GPIOB->INDR & WIRE_PIN) {
        frame |= 1U << bit;
      }
      sample += BIT_TICKS;
    }
    interrupts();
    // Check even parity locally so the next start bit is not missed.
    uint16_t parity = frame & 0x1FF;
    parity ^= parity >> 8;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;
    if (!(frame & 0x200) || (parity & 1)) {
      return count;
    }
    data[count++] = (uint8_t)frame;
  }
  return count;
}

void updateLEDs() {
  if (txOn && millis() - lastTX >= LED_TIME_MS) {
    digitalWrite(LED_TX, LOW);
    txOn = false;
  }
  if (rxOn && millis() - lastRX >= LED_TIME_MS) {
    digitalWrite(LED_RX, LOW);
    rxOn = false;
  }
}
