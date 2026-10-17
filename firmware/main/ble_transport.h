#pragma once

#include <stdbool.h>
#include <stdint.h>

void ble_transport_start(void);
void ble_transport_open_pairing(void);
void ble_transport_notify_status(uint8_t state, uint16_t value);
bool ble_transport_has_owner(void);
