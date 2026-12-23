#pragma once

#include <stdbool.h>
#include <stdint.h>

void display_init(void);
void display_show_connection(bool connected, bool has_owner);
void display_show_status(const char *line_one, const char *line_two);
void display_show_pairing_code(uint32_t code);
