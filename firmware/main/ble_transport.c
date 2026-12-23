#include "ble_transport.h"

#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gatt.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nvs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "clear_text.h"
#include "display.h"
#include "keyboard.h"
#include "protocol.h"

void ble_store_config_init(void);

static const char *TAG = "ble";

static const ble_uuid128_t s_service_uuid = BLE_UUID128_INIT(
    0x01, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x70, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_control_uuid = BLE_UUID128_INIT(
    0x01, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x71, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_text_uuid = BLE_UUID128_INIT(
    0x01, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x72, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_status_uuid = BLE_UUID128_INIT(
    0x01, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x73, 0x2d, 0x6f, 0x7b);

static uint16_t s_control_handle;
static uint16_t s_text_handle;
static uint16_t s_status_handle;
static uint16_t s_connection_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;
static bool s_authenticated;
static bool s_has_owner;
static uint8_t s_owner_token[ASCIIDROP_OWNER_TOKEN_BYTES];
static bool s_pairing_open;
static uint32_t s_pairing_code;
static TickType_t s_pairing_expires;
static uint8_t s_received_text[ASCIIDROP_MAX_TEXT_BYTES];
static uint16_t s_expected_length;
static uint16_t s_received_length;
static uint32_t s_expected_crc;
static bool s_receiving;
static bool s_secure;

static void reset_transfer(void)
{
    clear_text(s_received_text, s_received_length);
    s_received_length = 0;
    s_expected_length = 0;
    s_expected_crc = 0;
    s_receiving = false;
    s_secure = false;
}

static int gatt_access(uint16_t connection_handle, uint16_t attribute_handle,
                       struct ble_gatt_access_ctxt *context, void *argument);
static int gap_event(struct ble_gap_event *event, void *argument);
static void start_advertising(void);

static const struct ble_gatt_chr_def s_characteristics[] = {
    {
        .uuid = &s_control_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
        .val_handle = &s_control_handle,
    },
    {
        .uuid = &s_text_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC,
        .val_handle = &s_text_handle,
    },
    {
        .uuid = &s_status_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ,
        .val_handle = &s_status_handle,
    },
    {0},
};

static const struct ble_gatt_svc_def s_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_service_uuid.u,
        .characteristics = s_characteristics,
    },
    {0},
};

static uint16_t read_u16(const uint8_t *value)
{
    return (uint16_t)value[0] | ((uint16_t)value[1] << 8);
}

static uint32_t read_u32(const uint8_t *value)
{
    return (uint32_t)value[0] | ((uint32_t)value[1] << 8) | ((uint32_t)value[2] << 16) | ((uint32_t)value[3] << 24);
}

static void save_owner_token(void)
{
    nvs_handle_t nvs;
    if (nvs_open("asciidrop", NVS_READWRITE, &nvs) != ESP_OK) {
        return;
    }
    nvs_set_blob(nvs, "owner_token", s_owner_token, sizeof(s_owner_token));
    nvs_commit(nvs);
    nvs_close(nvs);
}

static void load_owner_token(void)
{
    nvs_handle_t nvs;
    size_t length = sizeof(s_owner_token);
    if (nvs_open("asciidrop", NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    s_has_owner = nvs_get_blob(nvs, "owner_token", s_owner_token, &length) == ESP_OK && length == sizeof(s_owner_token);
    nvs_close(nvs);
}

static bool pairing_is_open(void)
{
    if (s_pairing_open && xTaskGetTickCount() >= s_pairing_expires) {
        s_pairing_open = false;
        display_show_status("PAIRING EXPIRED", "HOLD TO TRY AGAIN");
    }
    return s_pairing_open;
}

static bool is_authenticated(uint16_t connection_handle)
{
    return s_authenticated && connection_handle == s_connection_handle;
}

void ble_transport_notify_status(uint8_t state, uint16_t value)
{
    if (s_connection_handle == BLE_HS_CONN_HANDLE_NONE || s_status_handle == 0) {
        return;
    }
    uint8_t payload[] = {state, value & 0xff, value >> 8};
    struct os_mbuf *buffer = ble_hs_mbuf_from_flat(payload, sizeof(payload));
    if (buffer != NULL) {
        ble_gatts_notify_custom(s_connection_handle, s_status_handle, buffer);
    }
}

static void notify_error(asciidrop_error_t error)
{
    ble_transport_notify_status(ASCIIDROP_STATUS_ERROR, error);
}

static int handle_control(uint16_t connection_handle, const uint8_t *buffer, uint16_t length)
{
    if (length == 0) {
        notify_error(ASCIIDROP_ERROR_BAD_FRAME);
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }

    switch (buffer[0]) {
    case ASCIIDROP_CMD_CLAIM:
        if (length != 1 + sizeof(uint32_t) + ASCIIDROP_OWNER_TOKEN_BYTES) {
            display_show_status("CLAIM FAILED", "BAD REQUEST");
            notify_error(ASCIIDROP_ERROR_BAD_FRAME);
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (!pairing_is_open()) {
            display_show_status("PAIRING CLOSED", "HOLD BOOT 3 SEC");
            notify_error(ASCIIDROP_ERROR_NOT_PAIRED);
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        }
        if (read_u32(&buffer[1]) != s_pairing_code) {
            display_show_status("CODE MISMATCH", "TRY AGAIN");
            notify_error(ASCIIDROP_ERROR_NOT_PAIRED);
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        }
        memcpy(s_owner_token, &buffer[5], sizeof(s_owner_token));
        s_has_owner = true;
        s_authenticated = true;
        s_pairing_open = false;
        save_owner_token();
        display_show_status("MAC PAIRED", "READY TO TYPE");
        ble_transport_notify_status(ASCIIDROP_STATUS_PAIRED, 0);
        return 0;

    case ASCIIDROP_CMD_AUTH:
        if (length != 1 + ASCIIDROP_OWNER_TOKEN_BYTES || !s_has_owner || memcmp(&buffer[1], s_owner_token, sizeof(s_owner_token)) != 0) {
            notify_error(ASCIIDROP_ERROR_NOT_AUTHENTICATED);
            return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
        }
        s_authenticated = true;
        ble_transport_notify_status(ASCIIDROP_STATUS_READY, 0);
        return 0;

    case ASCIIDROP_CMD_BEGIN_SECURE:
    case ASCIIDROP_CMD_BEGIN:
        reset_transfer();
        if (!is_authenticated(connection_handle) || length != 7) {
            notify_error(ASCIIDROP_ERROR_BAD_FRAME);
            return BLE_ATT_ERR_UNLIKELY;
        }
        s_expected_length = read_u16(&buffer[1]);
        s_expected_crc = read_u32(&buffer[3]);
        if (s_expected_length == 0 || s_expected_length > ASCIIDROP_MAX_TEXT_BYTES || keyboard_is_typing()) {
            notify_error(ASCIIDROP_ERROR_BUSY);
            return BLE_ATT_ERR_UNLIKELY;
        }
        s_secure = buffer[0] == ASCIIDROP_CMD_BEGIN_SECURE;
        s_receiving = true;
        ble_transport_notify_status(ASCIIDROP_STATUS_RECEIVING, 0);
        return 0;

    case ASCIIDROP_CMD_TYPE:
        if (!is_authenticated(connection_handle) || length != 1 || !s_receiving || s_received_length != s_expected_length) {
            notify_error(ASCIIDROP_ERROR_BAD_TEXT);
            return BLE_ATT_ERR_UNLIKELY;
        }
        if (esp_rom_crc32_le(0, s_received_text, s_received_length) != s_expected_crc) {
            notify_error(ASCIIDROP_ERROR_BAD_CHECKSUM);
            return BLE_ATT_ERR_UNLIKELY;
        }
        bool started = keyboard_start_typing(s_received_text, s_received_length, s_secure);
        reset_transfer();
        if (!started) {
            notify_error(ASCIIDROP_ERROR_BUSY);
            return BLE_ATT_ERR_UNLIKELY;
        }
        return 0;

    case ASCIIDROP_CMD_CANCEL:
        if (!is_authenticated(connection_handle) || length != 1) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        reset_transfer();
        keyboard_cancel();
        return 0;

    case ASCIIDROP_CMD_REPEAT:
        if (!is_authenticated(connection_handle) || length != 1 || !keyboard_repeat_last()) {
            notify_error(ASCIIDROP_ERROR_BAD_TEXT);
            return BLE_ATT_ERR_UNLIKELY;
        }
        return 0;

    case ASCIIDROP_CMD_SET_PERSISTENCE:
        if (!is_authenticated(connection_handle) || length != 2) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        keyboard_set_persistent_last_text(buffer[1] != 0);
        return 0;

    default:
        notify_error(ASCIIDROP_ERROR_BAD_FRAME);
        return BLE_ATT_ERR_UNLIKELY;
    }
}

static int handle_text(uint16_t connection_handle, const uint8_t *buffer, uint16_t length)
{
    if (!is_authenticated(connection_handle) || !s_receiving || length < 4 || buffer[0] != ASCIIDROP_TEXT_CHUNK) {
        notify_error(ASCIIDROP_ERROR_BAD_FRAME);
        return BLE_ATT_ERR_UNLIKELY;
    }
    uint16_t offset = read_u16(&buffer[1]);
    uint16_t payload_length = length - 3;
    if (offset != s_received_length || offset + payload_length > s_expected_length) {
        notify_error(ASCIIDROP_ERROR_BAD_FRAME);
        return BLE_ATT_ERR_UNLIKELY;
    }
    memcpy(&s_received_text[offset], &buffer[3], payload_length);
    s_received_length += payload_length;
    ble_transport_notify_status(ASCIIDROP_STATUS_RECEIVING, s_received_length);
    return 0;
}

static int gatt_access(uint16_t connection_handle, uint16_t attribute_handle,
                       struct ble_gatt_access_ctxt *context, void *argument)
{
    (void)argument;
    if (context->op == BLE_GATT_ACCESS_OP_READ_CHR && attribute_handle == s_status_handle) {
        const uint8_t ready[] = {ASCIIDROP_STATUS_READY, 0, 0};
        return os_mbuf_append(context->om, ready, sizeof(ready)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    uint16_t length = OS_MBUF_PKTLEN(context->om);
    uint8_t buffer[512];
    if (length > sizeof(buffer)) {
        reset_transfer();
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    int result = BLE_ATT_ERR_UNLIKELY;
    if (os_mbuf_copydata(context->om, 0, length, buffer) == 0) {
        if (attribute_handle == s_control_handle) {
            result = handle_control(connection_handle, buffer, length);
        } else if (attribute_handle == s_text_handle) {
            result = handle_text(connection_handle, buffer, length);
        }
    }
    clear_text(buffer, length);
    if (result != 0) {
        reset_transfer();
    }
    return result;
}

static void start_advertising(void)
{
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &s_service_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    int result = ble_gap_adv_set_fields(&fields);
    if (result != 0) {
        ESP_LOGE(TAG, "advertisement fields failed: %d", result);
        return;
    }

    // Flags and the 128-bit service leave only 10 bytes for an 11-byte name field.
    const char *device_name = ble_svc_gap_device_name();
    struct ble_hs_adv_fields response = {0};
    response.name = (uint8_t *)device_name;
    response.name_len = strlen(device_name);
    response.name_is_complete = 1;
    result = ble_gap_adv_rsp_set_fields(&response);
    if (result != 0) {
        ESP_LOGE(TAG, "scan response failed: %d", result);
        return;
    }

    struct ble_gap_adv_params parameters = {0};
    parameters.conn_mode = BLE_GAP_CONN_MODE_UND;
    parameters.disc_mode = BLE_GAP_DISC_MODE_GEN;
    result = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &parameters, gap_event, NULL);
    if (result != 0) {
        ESP_LOGE(TAG, "advertising failed: %d", result);
    }
}

static int gap_event(struct ble_gap_event *event, void *argument)
{
    (void)argument;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_connection_handle = event->connect.conn_handle;
            s_authenticated = false;
            ESP_LOGI(TAG, "BLE connected");
            ble_gap_security_initiate(s_connection_handle);
        } else {
            start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        reset_transfer();
        s_connection_handle = BLE_HS_CONN_HANDLE_NONE;
        s_authenticated = false;
        ESP_LOGI(TAG, "BLE disconnected: %d", event->disconnect.reason);
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "BLE encryption changed: %d", event->enc_change.status);
        return 0;

    default:
        return 0;
    }
}

static void on_stack_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset: %d", reason);
}

static void on_stack_sync(void)
{
    int result = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (result == 0) {
        start_advertising();
    }
}

static void nimble_host_task(void *parameter)
{
    (void)parameter;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_transport_open_pairing(void)
{
    s_pairing_code = 1000 + (esp_random() % 9000);
    s_pairing_open = true;
    s_pairing_expires = xTaskGetTickCount() + pdMS_TO_TICKS(60000);
    display_show_pairing_code(s_pairing_code);
    ble_transport_notify_status(ASCIIDROP_STATUS_PAIRING_OPEN, 0);
    ESP_LOGI(TAG, "physical pairing window opened");
}

bool ble_transport_has_owner(void)
{
    return s_has_owner;
}

void ble_transport_start(void)
{
    load_owner_token();
    ESP_ERROR_CHECK(nimble_port_init());

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("AsciiDrop");
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_services));

    ble_hs_cfg.reset_cb = on_stack_reset;
    ble_hs_cfg.sync_cb = on_stack_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_store_config_init();

    nimble_port_freertos_init(nimble_host_task);
    ESP_LOGI(TAG, "BLE transport ready");
}
