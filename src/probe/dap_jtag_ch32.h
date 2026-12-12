#pragma once

#include <Arduino.h>


void dap_host_jtag_disconnect(void);
uint16_t dap_host_jtag_request(uint8_t *req, uint16_t len, uint8_t *resp);
