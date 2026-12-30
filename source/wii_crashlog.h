#pragma once
#include <stdint.h>
void crashlog_reserve(void);
void crashlog_mounted(void);
void crashlog_input(uint64_t buttons);
void crashlog_recovery(const void *stub, unsigned size, unsigned image_size);
