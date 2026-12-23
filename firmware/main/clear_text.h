#pragma once

#include <stddef.h>
#include <stdint.h>

// Volatile writes keep the compiler from removing the erase after the last use.
static inline void clear_text(uint8_t *data, size_t length)
{
    volatile uint8_t *p = data;
    while (length--) {
        *p++ = 0;
    }
}
