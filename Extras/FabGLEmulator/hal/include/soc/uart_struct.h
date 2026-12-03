// FabGL Emulator
#pragma once
#include "emu_idf.h"

// the UART registers are not emulated (fabgl::SerialPort is replaced by hal/src/serial.cpp)
typedef struct emu_uart_dev_s uart_dev_t;
