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
#include "device/usbd_pvt.h"

const uint32_t LED_TIME_MS = 40;
const uint32_t BREAK_RECOVERY_MS = 100;
uint32_t currentBaud;
// Keep the bytes in TinyUSB's RX FIFO and remember their original line speed.
uint32_t queuedBaud[CFG_TUD_CDC_RX_BUFSIZE];
size_t baudTail, queuedBytes;
volatile uint8_t replies[512];
volatile uint32_t dmaWraps;
uint32_t tail, lastHead;
const uint16_t WIRE_PIN = GPIO_Pin_6;
uint32_t lastTX, lastRX, breakEnd;
bool txOn, rxOn;
bool recovering;
bool dmaReady;

extern "C" void DMA1_Channel5_IRQHandler(void)
    __attribute__((interrupt("WCH-Interrupt-fast")));

void setup() {
  Serial.begin(115200);
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOB |
                         RCC_APB2Periph_USART1, ENABLE);
  // Free PA13 and PA14 for the two yellow LEDs.
  GPIO_PinRemapConfig(GPIO_Remap_SWJ_Disable, ENABLE);
  pinMode(LED_TX, OUTPUT);
  pinMode(LED_RX, OUTPUT);
  digitalWrite(LED_TX, LOW);
  digitalWrite(LED_RX, LOW);

  // Single-wire USART1 on PB6 (QT yellow). The AVR supplies the pull-up.
  GPIO_PinRemapConfig(GPIO_Remap_USART1, ENABLE);
  GPIO_SetBits(GPIOB, WIRE_PIN);
  setLine(GPIO_Mode_Out_OD);

  // Circular RX DMA keeps receiving while the USB host reads the echo.
  RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
  DMA_DeInit(DMA1_Channel5);
  DMA_InitTypeDef dma = {};
  dma.DMA_PeripheralBaseAddr = (uint32_t)&USART1->DATAR;
  dma.DMA_MemoryBaseAddr = (uint32_t)replies;
  dma.DMA_DIR = DMA_DIR_PeripheralSRC;
  dma.DMA_BufferSize = sizeof(replies);
  dma.DMA_MemoryInc = DMA_MemoryInc_Enable;
  dma.DMA_Mode = DMA_Mode_Circular;
  dma.DMA_Priority = DMA_Priority_High;
  DMA_Init(DMA1_Channel5, &dma);
  DMA_ClearFlag(DMA1_FLAG_GL5);
  NVIC_ClearPendingIRQ(DMA1_Channel5_IRQn);
  DMA_ITConfig(DMA1_Channel5, DMA_IT_TC, ENABLE);
  NVIC_EnableIRQ(DMA1_Channel5_IRQn);
  DMA_Cmd(DMA1_Channel5, ENABLE);
  dmaReady = true;
}

void loop() {
  updateLEDs();
  // TinyUSB can retain its FIFOs between a bus reset and the next mount.
  if (!tud_cdc_ready()) {
    return;
  }
  // Keep servicing USB while the AVR recovers from a slow BREAK. An
  // immediate SYNC after changing the baud rate can miss the first reply.
  if (recovering) {
    if (millis() - breakEnd < BREAK_RECOVERY_MS) {
      return;
    }
    recovering = false;
  }

  // A 300-baud zero takes priority over errors and replies from the old
  // exchange. Keep the host queue intact. Once the USART is off, a second
  // BREAK must leave the first BREAK's echo alone.
  uint8_t next;
  if (currentBaud && queuedBytes && queuedBaud[baudTail] == 300 &&
      tud_cdc_peek(&next) && next == 0) {
    releaseWire();
    tud_cdc_write_clear();
  }

  // Show activity when DMA receives bytes, even if USB is backed up.
  uint32_t head = receivedBytes();
  if (receiveError()) {
    abortTransfer();
    return;
  }
  if (head != lastHead) {
    lastHead = head;
    lastRX = millis();
    rxOn = true;
    digitalWrite(LED_RX, HIGH);
  }

  // With DTR low TinyUSB can overwrite queued bytes. Leave unsent replies
  // in the DMA ring and retry on the next pass through loop().
  uint8_t packet[64];
  size_t room = tud_cdc_write_available();
  if (tail != head) {
    size_t count = head - tail;
    if (count > sizeof(replies)) {
      abortTransfer();
      return;
    }
    if (count > sizeof(packet)) {
      count = sizeof(packet);
    }
    if (count > room) {
      count = room;
    }
    if (count) {
      // Check for DMA overrun and USART errors again before committing to USB.
      for (size_t i = 0; i < count; i++) {
        packet[i] = replies[(tail + i) % sizeof(replies)];
      }
      if (receivedBytes() - tail > sizeof(replies) || receiveError()) {
        abortTransfer();
        return;
      }
      tail += tud_cdc_write(packet, count);
    }
    tud_cdc_write_flush();
    return;
  }

  // Reserve space for the entire echo before sending anything to the AVR.
  // This loop is the only writer to the USB TX FIFO.
  if (!queuedBytes || !room) {
    return;
  }
  // Never combine different speeds. Each 300-baud zero needs its own BREAK.
  uint32_t baud = queuedBaud[baudTail];
  size_t count = 1;
  while (baud != 300 && count < queuedBytes && count < sizeof(packet) &&
         queuedBaud[(baudTail + count) % CFG_TUD_CDC_RX_BUFSIZE] == baud) {
    count++;
  }
  if (count > room) {
    return;
  }
  count = tud_cdc_read(packet, count);
  if (count == 0) {
    return;
  }
  baudTail = (baudTail + count) % CFG_TUD_CDC_RX_BUFSIZE;
  queuedBytes -= count;

  // Leave 1200-baud bootloader entry to TinyUSB.
  if (baud == 300) {
    if (packet[0] != 0) {
      return;
    }
  } else if (baud < 9600 || baud > 115200) {
    return;
  }
  digitalWrite(LED_TX, HIGH);
  txOn = true;
  lastTX = millis();
  if (baud == 300) {
    // 300 baud is below the USART range. Hold the line low for a slow zero.
    recovering = true;
    GPIOB->BCR = WIRE_PIN;
    bool connected = waitDuringBreak(30);
    GPIOB->BSHR = WIRE_PIN;
    if (!connected || !waitDuringBreak(4)) {
      recovering = false;
      return;
    }
    breakEnd = millis();
  } else {
    if (baud != currentBaud) {
      configureUART(baud);
    }
    if (!transmit(packet, count)) {
      abortTransfer();
      return;
    }
  }
  // SerialUPDI expects the host bytes echoed before any target reply.
  tud_cdc_write(packet, count);
  tud_cdc_write_flush();
}

// A close and reopen can both happen inside one tud_task() call. Handle each
// acknowledged DTR drop before TinyUSB processes the next host packet.
bool cdcControl(uint8_t rhport, uint8_t stage,
                const tusb_control_request_t *request) {
  bool closing = stage == CONTROL_STAGE_ACK &&
                 request->bRequest == CDC_REQUEST_SET_CONTROL_LINE_STATE &&
                 !(request->wValue & CDC_CONTROL_LINE_STATE_DTR) &&
                 (tud_cdc_get_line_state() & CDC_CONTROL_LINE_STATE_DTR);
  // Keep Adafruit TinyUSB's line-state callback and 1200-baud boot entry.
  if (!cdcd_control_xfer_cb(rhport, stage, request)) {
    return false;
  }
  if (closing) {
    abortTransfer();
  }
  return true;
}

extern "C" const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *count) {
  // Application drivers get first choice of interfaces. The built-in CDC
  // driver still initializes and resets its buffers, so do that only once.
  static const usbd_class_driver_t driver = {
      .name = "SerialUPDI",
      .init = []() {},
      .deinit = nullptr,
      .reset = [](uint8_t) {},
      .open = cdcd_open,
      .control_xfer_cb = cdcControl,
      .xfer_cb = cdcd_xfer_cb,
      .xfer_isr = nullptr,
      .sof = nullptr,
  };
  *count = 1;
  return &driver;
}

bool waitDuringBreak(uint32_t duration) {
  // Watch for a port close or remount even during the slow pulse.
  uint32_t start = millis();
  while (millis() - start < duration) {
    yield();
    if (!recovering || !tud_cdc_ready()) {
      return false;
    }
  }
  return true;
}

void resetTransfer() {
  queuedBytes = 0;
  recovering = false;
  // A USB reset can leave Jaywalk powered. Stop late replies and skip
  // unread bytes. The first mount can happen before DMA is initialized.
  if (dmaReady) {
    releaseWire();
  }
}

extern "C" void tud_mount_cb(void) {
  // TinyUSB has already cleared both CDC FIFOs for the new session.
  resetTransfer();
}

extern "C" void tud_cdc_rx_cb(uint8_t itf) {
  if (itf != 0) {
    return;
  }
  // This callback runs in TinyUSB's task. A later baud change must not
  // reinterpret bytes waiting for USB space or the BREAK recovery delay.
  size_t available = tud_cdc_available();
  uint32_t baud = Serial.baud();
  while (queuedBytes < available) {
    queuedBaud[(baudTail + queuedBytes) % CFG_TUD_CDC_RX_BUFSIZE] = baud;
    queuedBytes++;
  }
}

extern "C" void DMA1_Channel5_IRQHandler(void) {
  if (DMA_GetITStatus(DMA1_IT_TC5)) {
    DMA_ClearITPendingBit(DMA1_IT_TC5);
    dmaWraps++;
  }
}

uint32_t receivedBytes() {
  // Count full turns as well as the position so a full ring isn't empty.
  // DMA keeps running while its IRQ is masked. Account for a pending wrap
  // and retry if the counter reloads during the snapshot.
  NVIC_DisableIRQ(DMA1_Channel5_IRQn);
  uint32_t remaining;
  do {
    if (DMA_GetFlagStatus(DMA1_FLAG_TC5)) {
      DMA_ClearFlag(DMA1_FLAG_TC5);
      dmaWraps++;
    }
    remaining = DMA1_Channel5->CNTR;
  } while (!remaining || DMA_GetFlagStatus(DMA1_FLAG_TC5));
  uint32_t head = dmaWraps * sizeof(replies) + sizeof(replies) - remaining;
  NVIC_EnableIRQ(DMA1_Channel5_IRQn);
  return head;
}

void releaseWire() {
  GPIO_SetBits(GPIOB, WIRE_PIN);
  setLine(GPIO_Mode_Out_OD);
  USART_Cmd(USART1, DISABLE);
  currentBaud = 0;
  // Discard unread replies after stopping the receiver.
  tail = receivedBytes();
  lastHead = tail;
}

bool receiveError() {
  // DMA stores only the data. On any receive fault, stop the USART until
  // the next command reinitializes it and clears the latched error flags.
  const uint16_t errors =
      USART_FLAG_PE | USART_FLAG_FE | USART_FLAG_NE | USART_FLAG_ORE;
  return currentBaud && (USART1->STATR & errors);
}

void abortTransfer() {
  resetTransfer();
  // Drop stale commands and unsent replies. An IN packet already on the
  // wire cannot be recalled.
  tud_cdc_read_flush();
  tud_cdc_write_clear();
}

void setLine(GPIOMode_TypeDef mode) {
  GPIO_InitTypeDef pin = {};
  pin.GPIO_Pin = WIRE_PIN;
  pin.GPIO_Speed = GPIO_Speed_10MHz;
  pin.GPIO_Mode = mode;
  GPIO_Init(GPIOB, &pin);
}

void configureUART(uint32_t baud) {
  USART_DeInit(USART1);
  USART_InitTypeDef uart = {};
  uart.USART_BaudRate = baud;
  uart.USART_WordLength = USART_WordLength_9b; // Eight data bits plus parity
  uart.USART_Parity = USART_Parity_Even;
  uart.USART_StopBits = USART_StopBits_2;
  uart.USART_Mode = USART_Mode_Tx;
  USART_Init(USART1, &uart);
  USART_HalfDuplexCmd(USART1, ENABLE);
  USART_DMACmd(USART1, USART_DMAReq_Rx, ENABLE);
  USART_Cmd(USART1, ENABLE);
  setLine(GPIO_Mode_AF_OD);
  currentBaud = baud;
}

bool transmit(const uint8_t *data, size_t length) {
  // Disable RX during our own frames. Wait through both stop bits before
  // releasing the wire, then let the AVR take as long as it needs to reply.
  USART1->CTLR1 = (USART1->CTLR1 & ~USART_Mode_Rx) | USART_Mode_Tx;
  uint32_t start = millis();
  for (size_t i = 0; i < length; i++) {
    while (!(USART1->STATR & USART_FLAG_TXE)) {
      if (millis() - start >= 100) {
        return false;
      }
    }
    USART1->DATAR = data[i];
  }
  while (!(USART1->STATR & USART_FLAG_TC)) {
    if (millis() - start >= 100) {
      return false;
    }
  }
  USART1->CTLR1 = (USART1->CTLR1 & ~USART_Mode_Tx) | USART_Mode_Rx;
  return true;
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
