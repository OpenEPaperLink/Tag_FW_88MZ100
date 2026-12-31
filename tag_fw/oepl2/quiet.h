// Release builds (QUIET, the Makefile's default): no UART log. Force-included in front of every source, so printf
// compiles to nothing, arguments and all: log calls must not do work that matters. setupUART() leaves the UART off.
// A debug build (make LOG=1) has the log, at 115200 baud.
#pragma once
#include <stdio.h>
#include "../mz100/printf.h"
#undef printf
#define printf(...) ((void)0)
