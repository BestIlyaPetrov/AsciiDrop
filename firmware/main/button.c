#include "button.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ble_transport.h"
#include "display.h"
#include "keyboard.h"

#define BUTTON_GPIO GPIO_NUM_0
#define POLL_MS 20
#define LONG_PRESS_MS 3000

static const char *TAG = "button";

static void button_task(void *unused)
{
    bool pressed = false;
    bool cancelled_typing = false;
    TickType_t pressed_at = 0;

    while (true) {
        bool now_pressed = gpio_get_level(BUTTON_GPIO) == 0;
        if (now_pressed && !pressed) {
            pressed = true;
            cancelled_typing = keyboard_is_typing();
            pressed_at = xTaskGetTickCount();
            if (cancelled_typing) {
                keyboard_cancel();
                display_show_status("TYPING STOPPED", "");
            }
        }

        if (!now_pressed && pressed) {
            TickType_t held_ms = pdTICKS_TO_MS(xTaskGetTickCount() - pressed_at);
            pressed = false;
            if (cancelled_typing) {
                cancelled_typing = false;
            } else if (held_ms >= LONG_PRESS_MS) {
                ble_transport_open_pairing();
            } else if (!keyboard_repeat_last()) {
                display_show_status("NO LAST TEXT", "");
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

void button_init(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = BIT64(BUTTON_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&config));
    xTaskCreate(button_task, "button", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "BOOT button ready");
}
