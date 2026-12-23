#include "keyboard.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "class/cdc/cdc_device.h"
#include "class/hid/hid_device.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"

#include "ble_transport.h"
#include "clear_text.h"
#include "display.h"
#include "protocol.h"

static const char *TAG = "keyboard";

enum {
    ITF_NUM_HID,
    ITF_NUM_CDC,
    ITF_NUM_CDC_DATA,
    ITF_NUM_TOTAL,
};

#define ASCIIDROP_USB_DESCRIPTOR_LENGTH (TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN + TUD_CDC_DESC_LEN)
#define HID_ENDPOINT 0x81
#define CDC_NOTIFICATION_ENDPOINT 0x82
#define CDC_OUT_ENDPOINT 0x03
#define CDC_IN_ENDPOINT 0x83
#define HID_POLL_INTERVAL_MS 10
#define KEY_DELAY_MS 3

static const uint8_t hid_report_descriptor[] = {
    TUD_HID_REPORT_DESC_KEYBOARD(),
};

static const char *usb_string_descriptor[] = {
    (char[]){0x09, 0x04},
    "AsciiDrop",
    "AsciiDrop Keyboard",
    "0001",
    "Keyboard",
    "Diagnostics",
};

static const uint8_t usb_configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, ASCIIDROP_USB_DESCRIPTOR_LENGTH, TUSB_DESC_CONFIG_ATT_REMOTE_WAKEUP, 100),
    TUD_HID_DESCRIPTOR(ITF_NUM_HID, 4, HID_ITF_PROTOCOL_KEYBOARD, sizeof(hid_report_descriptor), HID_ENDPOINT, 16, HID_POLL_INTERVAL_MS),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 5, CDC_NOTIFICATION_ENDPOINT, 8, CDC_OUT_ENDPOINT, CDC_IN_ENDPOINT, 64),
};

static uint8_t s_last_text[ASCIIDROP_MAX_TEXT_BYTES];
static size_t s_last_length;
static uint8_t s_pending_text[ASCIIDROP_MAX_TEXT_BYTES];
static size_t s_pending_length;
static bool s_pending_secure;
static atomic_bool s_typing;
static atomic_bool s_cancel_requested;
static bool s_persist_last_text;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_typing_task;

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    (void)instance;
    return hid_report_descriptor;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer, uint16_t reqlen)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize)
{
    (void)instance;
    (void)report_id;
    (void)report_type;
    (void)buffer;
    (void)bufsize;
}

static void log_to_cdc(const char *line)
{
    if (tud_cdc_connected()) {
        tud_cdc_write_str(line);
        tud_cdc_write_str("\r\n");
        tud_cdc_write_flush();
    }
}

static void save_last_text(void)
{
    nvs_handle_t nvs;
    if (nvs_open("asciidrop", NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    nvs_set_blob(nvs, "last_text", s_last_text, s_last_length);
    nvs_commit(nvs);
    nvs_close(nvs);
}

static void load_last_text(void)
{
    nvs_handle_t nvs;
    size_t length = sizeof(s_last_text);
    if (nvs_open("asciidrop", NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    if (nvs_get_blob(nvs, "last_text", s_last_text, &length) == ESP_OK && length <= sizeof(s_last_text)) {
        s_last_length = length;
    }
    nvs_close(nvs);
}

static bool key_for_ascii(uint8_t character, uint8_t *modifier, uint8_t *keycode)
{
    *modifier = 0;
    if (character >= 'a' && character <= 'z') {
        *keycode = HID_KEY_A + (character - 'a');
        return true;
    }
    if (character >= 'A' && character <= 'Z') {
        *modifier = KEYBOARD_MODIFIER_LEFTSHIFT;
        *keycode = HID_KEY_A + (character - 'A');
        return true;
    }
    if (character >= '1' && character <= '9') {
        *keycode = HID_KEY_1 + (character - '1');
        return true;
    }
    if (character == '0') {
        *keycode = HID_KEY_0;
        return true;
    }

    switch (character) {
    case ' ': *keycode = HID_KEY_SPACE; return true;
    case '\n': *keycode = HID_KEY_ENTER; return true;
    case '\t': *keycode = HID_KEY_TAB; return true;
    case '-': *keycode = HID_KEY_MINUS; return true;
    case '_': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_MINUS; return true;
    case '=': *keycode = HID_KEY_EQUAL; return true;
    case '+': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_EQUAL; return true;
    case '[': *keycode = HID_KEY_BRACKET_LEFT; return true;
    case '{': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_BRACKET_LEFT; return true;
    case ']': *keycode = HID_KEY_BRACKET_RIGHT; return true;
    case '}': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_BRACKET_RIGHT; return true;
    case '\\': *keycode = HID_KEY_BACKSLASH; return true;
    case '|': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_BACKSLASH; return true;
    case ';': *keycode = HID_KEY_SEMICOLON; return true;
    case ':': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_SEMICOLON; return true;
    case '\'': *keycode = HID_KEY_APOSTROPHE; return true;
    case '"': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_APOSTROPHE; return true;
    case '`': *keycode = HID_KEY_GRAVE; return true;
    case '~': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_GRAVE; return true;
    case ',': *keycode = HID_KEY_COMMA; return true;
    case '<': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_COMMA; return true;
    case '.': *keycode = HID_KEY_PERIOD; return true;
    case '>': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_PERIOD; return true;
    case '/': *keycode = HID_KEY_SLASH; return true;
    case '?': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_SLASH; return true;
    case '!': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_1; return true;
    case '@': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_2; return true;
    case '#': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_3; return true;
    case '$': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_4; return true;
    case '%': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_5; return true;
    case '^': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_6; return true;
    case '&': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_7; return true;
    case '*': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_8; return true;
    case '(': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_9; return true;
    case ')': *modifier = KEYBOARD_MODIFIER_LEFTSHIFT; *keycode = HID_KEY_0; return true;
    default: return false;
    }
}

static bool wait_until_hid_ready(void)
{
    while (!tud_hid_ready() && !s_cancel_requested) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return !s_cancel_requested;
}

static void type_buffer(const uint8_t *text, size_t length)
{
    char progress[40];
    bool invalid = false;
    display_show_status("TYPING", "PRESS TO STOP");
    ble_transport_notify_status(ASCIIDROP_STATUS_TYPING, 0);
    log_to_cdc("typing started");

    for (size_t index = 0; index < length && !s_cancel_requested; ++index) {
        uint8_t modifier;
        uint8_t keycode;
        if (text[index] == '\r') {
            continue;
        }
        if (!key_for_ascii(text[index], &modifier, &keycode)) {
            invalid = true;
            break;
        }
        if (!wait_until_hid_ready()) {
            break;
        }
        uint8_t keys[6] = {keycode};
        tud_hid_keyboard_report(0, modifier, keys);
        vTaskDelay(pdMS_TO_TICKS(KEY_DELAY_MS));
        if (!wait_until_hid_ready()) {
            break;
        }
        tud_hid_keyboard_report(0, 0, NULL);
        vTaskDelay(pdMS_TO_TICKS(KEY_DELAY_MS));

        if ((index + 1) % 32 == 0) {
            snprintf(progress, sizeof(progress), "%u / %u", (unsigned)(index + 1), (unsigned)length);
            display_show_status("TYPING", progress);
            ble_transport_notify_status(ASCIIDROP_STATUS_TYPING, (uint16_t)(index + 1));
        }
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool secure = s_pending_secure;
    bool cancelled = s_cancel_requested;
    clear_text(s_pending_text, s_pending_length);
    s_pending_length = 0;
    s_typing = false;
    xSemaphoreGive(s_lock);
    if (invalid) {
        display_show_status("INVALID TEXT", "");
        ble_transport_notify_status(ASCIIDROP_STATUS_ERROR, ASCIIDROP_ERROR_BAD_TEXT);
    } else if (cancelled) {
        display_show_status("TYPING STOPPED", "");
        log_to_cdc("typing cancelled");
    } else {
        display_show_status("DONE", secure ? "NOT SAVED" : "PRESS TO REPEAT");
        ble_transport_notify_status(ASCIIDROP_STATUS_DONE, (uint16_t)length);
        log_to_cdc("typing done");
    }
}

static void typing_task(void *unused)
{
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        type_buffer(s_pending_text, s_pending_length);
    }
}

void keyboard_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    load_last_text();

    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();
    tusb_cfg.descriptor.device = NULL;
    tusb_cfg.descriptor.full_speed_config = usb_configuration_descriptor;
    tusb_cfg.descriptor.string = usb_string_descriptor;
    tusb_cfg.descriptor.string_count = sizeof(usb_string_descriptor) / sizeof(usb_string_descriptor[0]);
    ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));

    xTaskCreate(typing_task, "type_text", 4096, NULL, 5, &s_typing_task);
    ESP_LOGI(TAG, "USB HID keyboard plus CDC diagnostics ready");
}

bool keyboard_start_typing(const uint8_t *text, size_t length, bool secure)
{
    if (length == 0 || length > sizeof(s_pending_text) || !tud_mounted()) {
        return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_typing) {
        xSemaphoreGive(s_lock);
        return false;
    }
    memcpy(s_pending_text, text, length);
    s_pending_length = length;
    s_pending_secure = secure;
    s_cancel_requested = false;
    s_typing = true;
    if (!secure) {
        memcpy(s_last_text, s_pending_text, length);
        s_last_length = length;
        if (s_persist_last_text) {
            save_last_text();
        }
    }
    xSemaphoreGive(s_lock);
    xTaskNotifyGive(s_typing_task);
    return true;
}

void keyboard_cancel(void)
{
    s_cancel_requested = true;
}

bool keyboard_repeat_last(void)
{
    if (s_last_length == 0) {
        return false;
    }
    return keyboard_start_typing(s_last_text, s_last_length, false);
}

bool keyboard_is_typing(void)
{
    return s_typing;
}

void keyboard_set_persistent_last_text(bool enabled)
{
    s_persist_last_text = enabled;
}
