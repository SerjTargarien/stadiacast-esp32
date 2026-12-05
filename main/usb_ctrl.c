#include "usb_ctrl.h"

#include <string.h>

#include "ble_provision.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "ota_updater.h"
#include "stadia_opus.h"
#include "stadia_transport.h"
#include "usb_audio.h"
#include "usb_gamepad.h"
#include "wifi_ap.h"

/*
 * Requests, all to the device with wValue 0x5344 ("SD"); anything else STALLs:
 *   0xC0 0xA0 GET_INFO    wIndex 0                          -> INFO
 *   0xC0 0xA1 GET_STATUS  wIndex 0                          -> STATUS
 *   0x40 0xA2 SET         wIndex setting ID, data u16 value
 *   0x40 0xA3 ACTION      wIndex action ID,  data u16 argument
 *
 * INFO (72 bytes): "SDNG", u8 protocol version, u8 length, u8[6] MAC,
 *   char[24] firmware version, u8[4] reserved, char[32] dongle Wi-Fi name
 *   (SSID). Strings are NUL-padded. Request at least 72 bytes.
 * STATUS (28 bytes): u8 length, u8 USB mode, u8 players, u8 flags (bit 0 mic
 *   muted, bit 1 auto-pair, bit 2 headset on P1, bit 3 home Wi-Fi saved),
 *   u16 mic gain q8, u16 stick deadzone, u8 TX power quarter-dBm, u8 Wi-Fi
 *   channel, u8[2] reserved, then for players 1-4: u8 flags (bit 0 connected),
 *   i8 battery % (-1 unknown), i8 signal dBm (-127 unknown), u8 charge state
 *   (0 unknown, 1 on battery, 2 charging, 3 full).
 * Little-endian. New fields are only ever appended.
 *
 * Requests are answered in the TinyUSB task from in-memory values. SET and
 * ACTION are validated there and run by a worker task that exists only while
 * requests keep arriving; it also refreshes the values that need Wi-Fi or
 * flash access (signal strength, home Wi-Fi saved).
 */

#define TAG             "usb_ctrl"
#define MARKER          0x5344
#define PROTO_VERSION   1
#define INFO_LEN        72
#define STATUS_LEN      28
#define REFRESH_MS      1000
#define WORKER_IDLE_US  (15 * 1000000LL)
#define REBOOT_DELAY_MS 500

enum { REQ_GET_INFO = 0xA0, REQ_GET_STATUS, REQ_SET, REQ_ACTION };
enum { SET_MODE = 1, SET_PLAYERS, SET_MIC_MUTED, SET_MIC_GAIN, SET_DEADZONE, SET_TX_POWER, SET_AUTO_PAIR };
enum { ACT_IDENTIFY = 1, ACT_PAIR, ACT_UPDATE, ACT_REBOOT };

typedef struct {
    uint8_t  req;
    uint8_t  id;
    uint16_t value;
} job_t;

static uint8_t s_info[INFO_LEN];
static uint8_t s_status[STATUS_LEN];
static uint8_t s_out[2];
static QueueHandle_t s_jobs;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_worker_running;
static int64_t s_last_req_us;
static volatile int8_t s_rssi[USB_MAX_PLAYERS];
static volatile bool s_home_wifi;

static bool read_home_wifi(void) {
    char ssid[33];
    ota_updater_get_config(ssid, sizeof(ssid), NULL, 0);
    return ssid[0] != '\0';
}

static void refresh_cache(void) {
    uint8_t max_p = usb_gamepad_get_max_players();
    for (int i = 0; i < USB_MAX_PLAYERS; i++) {
        uint32_t ip = stadia_transport_get_slot_peer_ip(i);
        bool on = i < max_p && stadia_transport_is_slot_ready(i) && ip != 0;
        s_rssi[i] = on ? (int8_t)wifi_ap_get_peer_rssi(ip, 0) : -127;
    }
    s_home_wifi = read_home_wifi();
}

static void reboot_soon(void) {
    vTaskDelay(pdMS_TO_TICKS(REBOOT_DELAY_MS));
    ota_updater_reboot_clean(false);
}

static void run_job(const job_t *j) {
    ESP_LOGI(TAG, "%s %u = %u", j->req == REQ_SET ? "Set" : "Action", j->id, j->value);
    if (j->req == REQ_SET) {
        switch (j->id) {
        case SET_MODE:
            if (usb_gamepad_save_mode((usb_gamepad_mode_t)j->value)) reboot_soon();
            break;
        case SET_PLAYERS:
            if (usb_gamepad_save_max_players((uint8_t)j->value)) reboot_soon();
            break;
        case SET_MIC_MUTED: usb_audio_set_mic_muted(j->value != 0); break;
        case SET_MIC_GAIN:  stadia_opus_set_mic_gain_q8(j->value); break;
        case SET_DEADZONE:  usb_gamepad_set_deadzone(j->value); break;
        case SET_TX_POWER:  (void)wifi_ap_set_tx_power((int8_t)j->value); break;
        case SET_AUTO_PAIR: ble_provision_set_auto(j->value != 0); break;
        }
    } else {
        switch (j->id) {
        case ACT_IDENTIFY:
            stadia_transport_set_rumble_slot(j->value, 0xC000, 0xC000);
            vTaskDelay(pdMS_TO_TICKS(250));
            stadia_transport_set_rumble_slot(j->value, 0, 0);
            break;
        case ACT_PAIR:   ble_provision_trigger_now(); break;
        case ACT_UPDATE: if (ota_updater_schedule_sta_ota()) reboot_soon(); break;
        case ACT_REBOOT: reboot_soon(); break;
        }
    }
}

static void worker_task(void *arg) {
    (void)arg;
    refresh_cache();
    int64_t last_refresh = esp_timer_get_time();
    for (;;) {
        job_t j;
        if (xQueueReceive(s_jobs, &j, pdMS_TO_TICKS(REFRESH_MS)) == pdTRUE) run_job(&j);
        int64_t now = esp_timer_get_time();
        if (now - last_refresh >= REFRESH_MS * 1000LL) {
            refresh_cache();
            last_refresh = now;
        }
        bool stop;
        portENTER_CRITICAL(&s_mux);
        stop = now - s_last_req_us > WORKER_IDLE_US;
        if (stop) {
            s_worker_running = false;
            for (int i = 0; i < USB_MAX_PLAYERS; i++) s_rssi[i] = -127;
        }
        portEXIT_CRITICAL(&s_mux);
        if (stop) break;
    }
    vTaskDelete(NULL);
}

/* Marks a request and starts the worker if it isn't running. */
static bool touch_worker(void) {
    bool start;
    portENTER_CRITICAL(&s_mux);
    s_last_req_us = esp_timer_get_time();
    start = !s_worker_running;
    if (start) s_worker_running = true;
    portEXIT_CRITICAL(&s_mux);
    if (start && xTaskCreate(worker_task, "usb_ctrl", 4096, NULL, 2, NULL) != pdPASS) {
        portENTER_CRITICAL(&s_mux);
        s_worker_running = false;
        portEXIT_CRITICAL(&s_mux);
        return false;
    }
    return true;
}

static bool valid_set(uint8_t id, uint16_t v) {
    switch (id) {
    case SET_MODE:      return v < USB_GAMEPAD_MODE_COUNT;
    case SET_PLAYERS:   return v >= 1 && v <= USB_MAX_PLAYERS;
    case SET_MIC_MUTED:
    case SET_AUTO_PAIR: return v <= 1;
    case SET_MIC_GAIN:  return v == 256 || v == 384 || v == 512 || v == 640;
    case SET_DEADZONE:  return v == 0 || v == 1310 || v == 2621;
    case SET_TX_POWER:  return v == 32 || v == 44 || v == 52 || v == 64 || v == 80;
    default:            return false;
    }
}

static bool valid_action(uint8_t id, uint16_t v) {
    switch (id) {
    case ACT_IDENTIFY: return v < usb_gamepad_get_max_players();
    case ACT_PAIR:
    case ACT_REBOOT:   return v == 0;
    case ACT_UPDATE:   return v == 0 && s_home_wifi;
    default:           return false;
    }
}

static void build_status(void) {
    uint8_t *s = s_status;
    uint8_t max_p = usb_gamepad_get_max_players();
    int8_t tx = WIFI_AP_DEFAULT_TX_QDBM;
    wifi_ap_get_config(NULL, 0, &tx);
    uint16_t gain = stadia_opus_get_mic_gain_q8();
    uint16_t dz = usb_gamepad_get_deadzone();

    memset(s, 0, STATUS_LEN);
    s[0] = STATUS_LEN;
    s[1] = (uint8_t)usb_gamepad_get_mode();
    s[2] = max_p;
    s[3] = (usb_audio_is_mic_muted() ? 0x01 : 0) | (ble_provision_get_auto() ? 0x02 : 0) |
           (stadia_transport_is_headset_plugged() ? 0x04 : 0) | (s_home_wifi ? 0x08 : 0);
    s[4] = gain & 0xFF;
    s[5] = gain >> 8;
    s[6] = dz & 0xFF;
    s[7] = dz >> 8;
    s[8] = (uint8_t)tx;
    s[9] = wifi_ap_get_channel();
    for (int i = 0; i < USB_MAX_PLAYERS; i++) {
        uint8_t *p = &s[12 + i * 4];
        bool on = i < max_p && stadia_transport_is_slot_ready(i);
        p[0] = on ? 0x01 : 0;
        p[1] = (uint8_t)(int8_t)(on ? stadia_transport_get_slot_battery_pct(i) : -1);
        p[2] = (uint8_t)(on ? s_rssi[i] : -127);
        p[3] = on ? (uint8_t)stadia_transport_get_slot_charge_state(i) : 0;
    }
}

bool usb_ctrl_xfer_cb(uint8_t rhport, uint8_t stage, tusb_control_request_t const *r) {
    if (!s_jobs || r->wValue != MARKER || r->bmRequestType_bit.recipient != TUSB_REQ_RCPT_DEVICE) {
        return false;
    }
    bool in = r->bmRequestType_bit.direction == TUSB_DIR_IN;

    switch (r->bRequest) {
    case REQ_GET_INFO:
    case REQ_GET_STATUS:
        if (!in || r->wIndex != 0) return false;
        if (stage != CONTROL_STAGE_SETUP) return true;
        (void)touch_worker();
        if (r->bRequest == REQ_GET_INFO) return tud_control_xfer(rhport, r, s_info, INFO_LEN);
        build_status();
        return tud_control_xfer(rhport, r, s_status, STATUS_LEN);

    case REQ_SET:
    case REQ_ACTION:
        if (in || r->wLength != 2 || r->wIndex > 0xFF) return false;
        if (stage == CONTROL_STAGE_SETUP) return tud_control_xfer(rhport, r, s_out, sizeof(s_out));
        if (stage == CONTROL_STAGE_DATA) {
            job_t j = {
                .req = r->bRequest,
                .id = (uint8_t)r->wIndex,
                .value = (uint16_t)(s_out[0] | (s_out[1] << 8)),
            };
            bool ok = (j.req == REQ_SET) ? valid_set(j.id, j.value) : valid_action(j.id, j.value);
            return ok && touch_worker() && xQueueSend(s_jobs, &j, 0) == pdTRUE;
        }
        return true;

    default:
        return false;
    }
}

void usb_ctrl_init(void) {
    memcpy(s_info, "SDNG", 4);
    s_info[4] = PROTO_VERSION;
    s_info[5] = INFO_LEN;
    (void)esp_efuse_mac_get_default(&s_info[6]);
    const esp_app_desc_t *app = esp_app_get_description();
    memcpy(&s_info[12], app->version, strnlen(app->version, 23)); /* NUL-padded */
    char ssid[33];
    wifi_ap_get_config(ssid, sizeof(ssid), NULL);
    memcpy(&s_info[40], ssid, strnlen(ssid, 32));

    for (int i = 0; i < USB_MAX_PLAYERS; i++) s_rssi[i] = -127;
    s_home_wifi = read_home_wifi();
    s_jobs = xQueueCreate(4, sizeof(job_t));
}
