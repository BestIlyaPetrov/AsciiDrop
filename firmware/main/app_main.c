#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "ble_transport.h"
#include "button.h"
#include "display.h"
#include "keyboard.h"

static const char *TAG = "asciidrop";

void app_main(void)
{
    esp_err_t result = nvs_flash_init();
    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        result = nvs_flash_init();
    }
    ESP_ERROR_CHECK(result);

    display_init();
    display_show_status("ASCIIDROP", "STARTING");
    keyboard_init();
    button_init();
    ble_transport_start();

    display_show_status("KEYBOARD READY", ble_transport_has_owner() ? "OWNER PAIRED" : "HOLD TO PAIR");
    ESP_LOGI(TAG, "AsciiDrop is ready");
}
