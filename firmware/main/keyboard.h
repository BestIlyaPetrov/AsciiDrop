#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void keyboard_init(void);
bool keyboard_start_typing(const uint8_t *text, size_t length, bool secure);
void keyboard_cancel(void);
bool keyboard_repeat_last(void);
bool keyboard_is_typing(void);
void keyboard_set_persistent_last_text(bool enabled);
