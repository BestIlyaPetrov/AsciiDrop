#include "ble_transport.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gatt.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"

#if !CONFIG_BT_NIMBLE_SM_SC || !CONFIG_BT_NIMBLE_SM_SC_ONLY || CONFIG_BT_NIMBLE_SM_LEGACY || \
    CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS || CONFIG_BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION
#error "Apply firmware/sdkconfig.defaults for authenticated LE Secure Connections"
#endif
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
    0x02, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x70, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_control_uuid = BLE_UUID128_INIT(
    0x02, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x71, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_text_uuid = BLE_UUID128_INIT(
    0x02, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x72, 0x2d, 0x6f, 0x7b);
static const ble_uuid128_t s_status_uuid = BLE_UUID128_INIT(
    0x02, 0x9a, 0x64, 0xc3, 0x1b, 0xae, 0xe0, 0x90, 0x37, 0x4e, 0x8a, 0x27, 0x73, 0x2d, 0x6f, 0x7b);

static uint16_t s_control_handle;
static uint16_t s_text_handle;
static uint16_t s_status_handle;
static uint16_t s_connection_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;
static bool s_authenticated;
static bool s_has_owner;
static uint8_t s_owner_token[ASCIIDROP_OWNER_TOKEN_BYTES];
static atomic_bool s_link_verified;
static atomic_bool s_pairing_open;
static bool s_passkey_issued;
static _Atomic TickType_t s_pairing_started;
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
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
        .min_key_size = 16,
        .val_handle = &s_control_handle,
    },
    {
        .uuid = &s_text_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN,
        .min_key_size = 16,
        .val_handle = &s_text_handle,
    },
    {
        .uuid = &s_status_uuid.u,
        .access_cb = gatt_access,
        .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ |
                 BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN |
                 BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC | BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN,
        .min_key_size = 16,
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

static bool save_owner_token(const uint8_t *token)
{
    nvs_handle_t nvs;
    if (nvs_open("asciidrop", NVS_READWRITE, &nvs) != ESP_OK) {
        return false;
    }
    bool saved = nvs_set_blob(nvs, "owner_sc", token, sizeof(s_owner_token)) == ESP_OK &&
                 nvs_commit(nvs) == ESP_OK;
    nvs_close(nvs);
    return saved;
}

static void load_owner_token(void)
{
    nvs_handle_t nvs;
    size_t length = sizeof(s_owner_token);
    if (nvs_open("asciidrop", NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    s_has_owner = nvs_get_blob(nvs, "owner_sc", s_owner_token, &length) == ESP_OK && length == sizeof(s_owner_token);
    nvs_close(nvs);
}

static bool pairing_is_open(void)
{
    if (s_pairing_open && xTaskGetTickCount() - s_pairing_started >= pdMS_TO_TICKS(60000)) {
        s_pairing_open = false;
        display_show_status("PAIRING EXPIRED", "HOLD TO TRY AGAIN");
    }
    return s_pairing_open;
}

// A restored bond may predate the SC-only firmware.
static bool verify_bond(uint16_t handle)
{
    struct ble_gap_conn_desc desc;
    if (handle != s_connection_handle || ble_gap_conn_find(handle, &desc) != 0 ||
        !desc.sec_state.encrypted || !desc.sec_state.authenticated ||
        !desc.sec_state.bonded || desc.sec_state.key_size != 16) {
        return false;
    }
    struct ble_store_key_sec key = {.peer_addr = desc.peer_id_addr};
    struct ble_store_value_sec bond;
    bool valid = ble_store_read_our_sec(&key, &bond) == 0
                 && bond.ltk_present && bond.sc && bond.authenticated && bond.key_size == 16;
    clear_text((uint8_t *)&bond, sizeof(bond));
    return valid;
}

static bool is_authenticated(uint16_t connection_handle)
{
    return s_authenticated && connection_handle == s_connection_handle;
}

void ble_transport_notify_status(uint8_t state, uint16_t value)
{
    if (s_connection_handle == BLE_HS_CONN_HANDLE_NONE || s_status_handle == 0 || !s_link_verified) {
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
        if (length != 1 + ASCIIDROP_OWNER_TOKEN_BYTES) {
            display_show_status("CLAIM FAILED", "BAD REQUEST");
            notify_error(ASCIIDROP_ERROR_BAD_FRAME);
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        if (!s_passkey_issued || !pairing_is_open()) {
            display_show_status("PAIRING CLOSED", "HOLD BOOT 3 SEC");
            notify_error(ASCIIDROP_ERROR_NOT_PAIRED);
            return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
        }
        if (!save_owner_token(&buffer[1])) {
            display_show_status("SAVE FAILED", "RETRY PAIRING");
            return BLE_ATT_ERR_UNLIKELY;
        }
        memcpy(s_owner_token, &buffer[1], sizeof(s_owner_token));
        s_passkey_issued = false;
        s_has_owner = true;
        s_authenticated = true;
        s_pairing_open = false;
        display_show_connection(true, s_has_owner);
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
    if (!s_link_verified || connection_handle != s_connection_handle) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    if (context->op == BLE_GATT_ACCESS_OP_READ_CHR && attribute_handle == s_status_handle) {
        const uint8_t ready[] = {ASCIIDROP_STATUS_READY, 2, s_passkey_issued && pairing_is_open()};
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
            s_link_verified = false;
            s_connection_handle = event->connect.conn_handle;
            s_authenticated = false;
            s_passkey_issued = false;
            ESP_LOGI(TAG, "BLE connected");
            display_show_connection(true, s_has_owner);
            ble_gap_security_initiate(s_connection_handle);
        } else {
            start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        s_link_verified = false;
        reset_transfer();
        s_connection_handle = BLE_HS_CONN_HANDLE_NONE;
        s_authenticated = false;
        display_show_connection(false, s_has_owner);
        if (s_passkey_issued) {
            display_show_status("RETRY PAIRING", "HOLD BOOT 3 SEC");
        }
        s_passkey_issued = false;
        ESP_LOGI(TAG, "BLE disconnected: %d", event->disconnect.reason);
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (!pairing_is_open() || ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) != 0 ||
            ble_store_util_delete_peer(&desc.peer_id_addr) != 0) {
            return BLE_GAP_REPEAT_PAIRING_IGNORE;
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        uint16_t handle = event->passkey.conn_handle;
        s_link_verified = false;
        s_authenticated = false;
        reset_transfer();
        if (handle == s_connection_handle && pairing_is_open() &&
            event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            display_show_pairing_code(io.passkey);
            s_passkey_issued = true;
            if (ble_sm_inject_io(handle, &io) == 0) {
                return 0;
            }
            s_passkey_issued = false;
        }
        display_show_status("PAIRING CLOSED", "HOLD BOOT 3 SEC");
        ble_gap_terminate(handle, BLE_ERR_AUTH_FAIL);
        return 0;
    }

    case BLE_GAP_EVENT_ENC_CHANGE:
        s_link_verified = event->enc_change.status == 0 && verify_bond(event->enc_change.conn_handle);
        if (!s_link_verified) {
            s_authenticated = false;
            s_passkey_issued = false;
            reset_transfer();
            display_show_status("PAIRING FAILED", "FORGET AND PAIR");
            ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
        } else if (s_passkey_issued) {
            display_show_status("LINK SECURED", "CHECK MAC");
        }
        return 0;

    default:
        return 0;
    }
}

static void on_stack_reset(int reason)
{
    s_connection_handle = BLE_HS_CONN_HANDLE_NONE;
    display_show_connection(false, s_has_owner);
    s_link_verified = false;
    s_passkey_issued = false;
    s_authenticated = false;
    reset_transfer();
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
    s_pairing_started = xTaskGetTickCount();
    s_pairing_open = true;
    display_show_status("PAIRING OPEN", "PAIR ON MAC");
    ble_transport_notify_status(ASCIIDROP_STATUS_PAIRING_OPEN, 0);
    ESP_LOGI(TAG, "physical pairing window opened");
}

void ble_transport_start(void)
{
    load_owner_token();
    display_show_connection(false, s_has_owner);
    ESP_ERROR_CHECK(nimble_port_init());

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("AsciiDrop");
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_services));

    ble_hs_cfg.reset_cb = on_stack_reset;
    ble_hs_cfg.sync_cb = on_stack_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sec_lvl = 4;
    ble_hs_cfg.sm_our_key_dist = BLE_HS_KEY_DIST_ID_KEY;
    ble_hs_cfg.sm_their_key_dist = BLE_HS_KEY_DIST_ID_KEY;
    ble_store_config_init();

    nimble_port_freertos_init(nimble_host_task);
    ESP_LOGI(TAG, "BLE transport ready");
}
