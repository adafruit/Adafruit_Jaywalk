#pragma once

#include <Adafruit_DAP.h>
#include <dap.h>

#include "probe/Adafruit_USBD_CMSISDAP.h"

#if !defined(ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK_UF2) && \
    !defined(ARDUINO_CH32V203G6_ADAFRUIT_JAYWALK) &&     \
    !defined(ARDUINO_CH32V203G6_ADAFRUIT_DAP_UF2) &&     \
    !defined(ARDUINO_CH32V203G6_ADAFRUIT_DAP)
#error "Select Adafruit Jaywalk in the Arduino board menu."
#endif

#define JAYWALK_USB_PRODUCT "Jaywalk UART CMSIS-DAP"
