#pragma once

#include <Adafruit_DAP.h>
#include <dap.h>

#include "probe/Adafruit_USBD_CMSISDAP.h"

#ifndef ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2
#error "Select Adafruit Jaywalk with the TinyUF2 upload method."
#endif

#define JAYWALK_USB_PRODUCT "Jaywalk UART CMSIS-DAP"
