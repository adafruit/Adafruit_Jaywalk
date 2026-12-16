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
// AVRDUDE's -b setting selects the wire speed (9600 through 115200 baud).
// TX shows host traffic. RX lights only for replies from the AVR.

#include <Adafruit_TinyUSB.h>

const uint32_t LED_TIME_MS = 40;
const uint32_t BREAK_RECOVERY_MS = 100;
const uint32_t TIMER_HZ = 12000000;
const uint16_t WIRE_PIN = GPIO_Pin_6;
uint32_t lastTX, lastRX, breakEnd;
bool txOn, rxOn;
bool recovering;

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

  // PB6 is TIM4 channel 1. Timestamp each start bit in hardware so USB
  // interrupt latency doesn't move the sampling point at higher speeds.
  RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM4, ENABLE);
  TIM_TimeBaseInitTypeDef timer = {};
  timer.TIM_Prescaler = F_CPU / TIMER_HZ - 1;
  timer.TIM_Period = 65535;
  TIM_TimeBaseInit(TIM4, &timer);
  TIM_ICInitTypeDef capture = {};
  capture.TIM_Channel = TIM_Channel_1;
  capture.TIM_ICPolarity = TIM_ICPolarity_Falling;
  capture.TIM_ICSelection = TIM_ICSelection_DirectTI;
  capture.TIM_ICPrescaler = TIM_ICPSC_DIV1;
  TIM_ICInit(TIM4, &capture);
  TIM_Cmd(TIM4, ENABLE);
}

void loop() {
  updateLEDs();
  // Keep servicing USB while the AVR recovers from a slow BREAK. An
  // immediate SYNC after changing the baud rate can miss the first reply.
  if (recovering) {
    if (millis() - breakEnd < BREAK_RECOVERY_MS) {
      return;
    }
    recovering = false;
  }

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

  // Leave 1200-baud bootloader entry to TinyUSB.
  if (baud == 300) {
    if (count != 1 || command[0] != 0) {
      return;
    }
  } else if (baud < 9600 || baud > 115200) {
    return;
  }
  digitalWrite(LED_TX, HIGH);
  txOn = true;
  lastTX = millis();
  uint8_t reply[512];
  size_t received = 0;
  if (baud == 300) {
    // AVRDUDE uses slow zero frames to recover with a double BREAK.
    GPIOB->BCR = WIRE_PIN;
    delay(30);
    GPIOB->BSHR = WIRE_PIN;
    delay(4);
    breakEnd = millis();
    recovering = true;
  } else {
    // Use the same USB line coding for the entire request and reply.
    uint16_t bitTicks = (TIMER_HZ + baud / 2) / baud;
    for (size_t i = 0; i < count; i++) {
      sendByte(command[i], bitTicks);
    }
    received = receiveBytes(reply, sizeof(reply), bitTicks);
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
void sendByte(uint8_t data, uint16_t bitTicks) {
  // Start bit 0, eight data bits, one even parity bit and two stop bits.
  uint16_t frame = (data << 1) | (__builtin_parity(data) << 9) | 0xC00;
  noInterrupts();
  uint16_t edge = TIM4->CNT;
  for (int bit = 0; bit < 12; bit++) {
    if (frame & 1) {
      GPIOB->BSHR = WIRE_PIN;
    } else {
      GPIOB->BCR = WIRE_PIN;
    }
    frame >>= 1;
    edge += bitTicks;
    while ((int16_t)(TIM4->CNT - edge) < 0) {}
  }
  interrupts();
}

__attribute__((section(".text"), noinline))
size_t receiveBytes(uint8_t *data, size_t capacity, uint16_t bitTicks) {
  size_t count = 0;
  // Discard falling edges from our own transmission.
  TIM4->INTFR = (uint16_t)~(TIM_FLAG_CC1 | TIM_FLAG_CC1OF);
  while (count < capacity) {
    // CTRLA.GTVAL defaults to 128 idle bits before the first response.
    uint32_t waitTicks = 12 * bitTicks;
    if (count == 0) {
      waitTicks = 160 * bitTicks;
    }
    // At 9600 baud this wait spans several wraps of the 16-bit timer.
    uint16_t previous = TIM4->CNT;
    while (!(TIM4->INTFR & TIM_FLAG_CC1)) {
      uint16_t now = TIM4->CNT;
      uint16_t elapsed = now - previous;
      if (elapsed >= waitTicks) {
        return count;
      }
      waitTicks -= elapsed;
      previous = now;
    }
    noInterrupts();
    uint16_t sample = TIM4->CH1CVR + bitTicks + bitTicks / 2;
    uint16_t frame = 0;
    for (int bit = 0; bit < 10; bit++) {
      while ((int16_t)(TIM4->CNT - sample) < 0) {}
      if (GPIOB->INDR & WIRE_PIN) {
        frame |= 1U << bit;
      }
      sample += bitTicks;
    }
    // Clear data-bit edges during the stop bits, before servicing USB.
    TIM4->INTFR = (uint16_t)~(TIM_FLAG_CC1 | TIM_FLAG_CC1OF);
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
