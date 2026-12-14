#include "ble_midi.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_midi_dec.h"
#include "ble_midi_enc.h"

void ble_store_config_init(void);

#define NOTIFY_RETRY_TICKS 10    /* how long to wait for the stack to free a buffer */
#define RX_PACKET_MAX      512   /* largest ATT value */
#define AUTH_GRACE_MS      10000 /* how long a central gets to show it is bonded */

static const char *TAG = "ble_midi";

/* 03B80E5A-EDE8-4B33-A751-6CE34EC4C700, bytes reversed */
static const ble_uuid128_t s_svc_uuid = BLE_UUID128_INIT(
    0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7, 0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03);
/* 7772E5DB-3868-4112-A1A9-F2669D106BF3, bytes reversed */
static const ble_uuid128_t s_chr_uuid = BLE_UUID128_INIT(
    0xF3, 0x6B, 0x10, 0x9D, 0x66, 0xF2, 0xA9, 0xA1, 0x12, 0x41, 0x68, 0x38, 0xDB, 0xE5, 0x72, 0x77);

static uint8_t s_own_addr_type;
static uint16_t s_val_handle;

/* Written by the NimBLE host task, read by the router task. */
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool s_subscribed;
static volatile uint16_t s_mtu = BLE_ATT_MTU_DFLT;
static volatile uint32_t s_session; /* bumped on every connect, disconnect and (un)subscribe */
/* The connected central may swap MIDI: it is bonded, or it came in while
 * the synth was open to new devices. */
static volatile bool s_allowed;

/* Pairing. Written by the NimBLE host task; the LED reads them. The synth takes
 * new devices while the pairing window is open or while nothing is bonded;
 * otherwise only bonded centrals get in. */
static volatile bool s_window_open;
static volatile bool s_has_bonds;
static volatile int s_window_seconds; /* set by any task before posting s_open_ev */
static bool s_events_ready;
static uint8_t s_default_sec_lvl;
static struct ble_npl_event s_open_ev;
static struct ble_npl_event s_forget_ev;
static struct ble_npl_callout s_window_timer;
static struct ble_npl_callout s_auth_timer;

/* Set before the stack starts. */
static char s_short_name[9]; /* in the advertisement: 8 characters fill it */

/* NimBLE host task only. */
static ble_midi_dec_t s_dec;
static ble_midi_rx_cb_t s_rx;
static void *s_rx_arg;

/* Router task only. */
static ble_midi_enc_t s_enc;
static uint32_t s_session_seen;
static uint32_t s_dropped;

static void advertise(void);

/* ---- GATT ---------------------------------------------------------- */

static void dec_out(const uint8_t *bytes, int len, void *ctx)
{
    (void)ctx;
    if (s_rx) {
        s_rx(bytes, len, s_rx_arg);
    }
}

static int chr_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn;
    (void)attr;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && s_allowed) {
        static uint8_t pkt[RX_PACKET_MAX];
        uint16_t len = 0;
        if (ble_hs_mbuf_to_flat(ctxt->om, pkt, sizeof(pkt), &len) == 0) {
            ble_midi_dec_packet(&s_dec, pkt, len);
        }
    }
    /* Reads return an empty value, as the BLE-MIDI spec asks. */
    return 0;
}

/* Device Information: who made it and what it is, as the USB device says. */
static int info_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn;
    (void)attr;
    const char *text = arg;
    return os_mbuf_append(ctxt->om, text, strlen(text)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_chr_uuid.u,
                .access_cb = chr_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_val_handle,
            },
            {0},
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(0x180A), /* Device Information */
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(0x2A29), /* Manufacturer Name */
                .access_cb = info_access,
                .arg = (void *)"Hellmark",
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = BLE_UUID16_DECLARE(0x2A24), /* Model Number */
                .access_cb = info_access,
                .arg = (void *)"Progestertone",
                .flags = BLE_GATT_CHR_F_READ,
            },
            {0},
        },
    },
    {0},
};

/* ---- sending ------------------------------------------------------- */

static void emit(const uint8_t *packet, int len, void *ctx)
{
    (void)ctx;
    uint16_t conn = s_conn;
    if (conn == BLE_HS_CONN_HANDLE_NONE || !s_subscribed || !s_allowed) {
        return;
    }
    for (int tries = 0; tries < NOTIFY_RETRY_TICKS; tries++) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(packet, (uint16_t)len);
        if (om) {
            int rc = ble_gatts_notify_custom(conn, s_val_handle, om); /* consumes om */
            if (rc == 0) {
                return;
            }
            if (rc != BLE_HS_ENOMEM) {
                break;
            }
        }
        vTaskDelay(1); /* stack out of buffers: let it send some */
    }
    s_dropped++;
    ESP_LOGW(TAG, "packet dropped (%lu so far)", (unsigned long)s_dropped);
}

static bool ready(void)
{
    uint32_t session = s_session;
    if (session != s_session_seen) {
        s_session_seen = session;
        ble_midi_enc_reset(&s_enc);
    }
    if (s_conn == BLE_HS_CONN_HANDLE_NONE || !s_subscribed || !s_allowed) {
        return false;
    }
    ble_midi_enc_set_max(&s_enc, s_mtu - 3);
    return true;
}

void ble_midi_send(const uint8_t *bytes, int len)
{
    if (ready()) {
        uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
        ble_midi_enc_add(&s_enc, ms, bytes, len);
    }
}

void ble_midi_flush(void)
{
    if (ready()) {
        ble_midi_enc_flush(&s_enc);
    }
}

/* ---- pairing (NimBLE host task) ------------------------------------ */

static bool open_to_new(void)
{
    return s_window_open || !s_has_bonds;
}

/* Call whenever the window opens or closes or the bonds change. */
static void update_security(void)
{
    int n = 0;
    if (ble_store_util_count(BLE_STORE_OBJ_TYPE_PEER_SEC, &n) != 0) {
        n = 0;
    }
    s_has_bonds = n > 0;
    /* Level 1 makes NimBLE turn down every pairing request. A bonded
     * central still gets in: restoring encryption isn't pairing. */
    ble_hs_cfg.sm_sec_lvl = open_to_new() ? s_default_sec_lvl : 1;
}

static void allow(void)
{
    s_allowed = true;
    s_session++;
    ble_npl_callout_stop(&s_auth_timer);
}

static void auth_timeout(struct ble_npl_event *ev)
{
    (void)ev;
    uint16_t conn = s_conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE && !s_allowed) {
        ESP_LOGW(TAG, "central isn't paired with the synth; press the pairing button to pair it");
        ble_gap_terminate(conn, BLE_ERR_AUTH_FAIL);
    }
}

static void window_close(struct ble_npl_event *ev)
{
    (void)ev;
    if (s_window_open) {
        s_window_open = false;
        update_security();
        ESP_LOGI(TAG, "pairing closed");
    }
}

static void window_open(struct ble_npl_event *ev)
{
    (void)ev;
    int seconds = s_window_seconds;
    s_window_open = true;
    update_security();
    ble_npl_callout_reset(&s_window_timer, ble_npl_time_ms_to_ticks32((uint32_t)seconds * 1000));
    ESP_LOGI(TAG, "pairing open for %d s%s", seconds,
             s_conn != BLE_HS_CONN_HANDLE_NONE ? " (disconnect the current device first)" : "");
}

static void forget_all(struct ble_npl_event *ev)
{
    (void)ev;
    ble_store_clear();
    update_security();
    ESP_LOGI(TAG, "forgot every paired device");
    uint16_t conn = s_conn;
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

/* ---- GAP ----------------------------------------------------------- */

static void request_fast_interval(uint16_t conn)
{
    /* 7.5-15 ms keeps latency down; the central picks what it allows. */
    const struct ble_gap_upd_params params = {
        .itvl_min = 6,
        .itvl_max = 12,
        .latency = 0,
        .supervision_timeout = 200,
    };
    int rc = ble_gap_update_params(conn, &params);
    if (rc != 0) {
        ESP_LOGW(TAG, "connection interval request failed: %d", rc);
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc desc;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            s_allowed = false;
            s_session++;
            ble_midi_dec_reset(&s_dec);
            if (open_to_new()) {
                allow();
                ESP_LOGI(TAG, "connected");
            } else {
                ble_npl_callout_reset(&s_auth_timer, ble_npl_time_ms_to_ticks32(AUTH_GRACE_MS));
                ESP_LOGI(TAG, "connected; waiting for it to show it is paired");
            }
            /* Ask for encryption: a bonded central restores it, a new one
             * pairs (and bonds) if the synth is open to new devices. */
            ble_gap_security_initiate(event->connect.conn_handle);
            request_fast_interval(event->connect.conn_handle);
        } else {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected (reason 0x%x)", event->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_allowed = false;
        ble_npl_callout_stop(&s_auth_timer);
        s_subscribed = false;
        s_mtu = BLE_ATT_MTU_DFLT;
        s_session++;
        ble_midi_dec_reset(&s_dec);
        advertise();
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ble_gap_conn_find(event->conn_update.conn_handle, &desc) == 0) {
            ESP_LOGI(TAG, "connection interval %.2f ms", desc.conn_itvl * 1.25);
        }
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_val_handle) {
            s_subscribed = event->subscribe.cur_notify;
            s_session++;
            ESP_LOGI(TAG, "%s", s_subscribed ? "listening for MIDI" : "stopped listening");
        }
        break;
    case BLE_GAP_EVENT_MTU:
        s_mtu = event->mtu.value;
        ESP_LOGI(TAG, "MTU %d", event->mtu.value);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0 &&
            ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0 && desc.sec_state.bonded) {
            update_security(); /* a new bond may just have been stored */
            if (!s_allowed) {
                allow();
                ESP_LOGI(TAG, "paired device recognized");
            }
        } else if (event->enc_change.status != 0) {
            ESP_LOGW(TAG, "encryption failed: %d", event->enc_change.status);
            if (!s_allowed) {
                ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
            }
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* The central lost its bond (e.g. "forget device") and pairs again.
         * This only gets this far while the synth is open to new devices: forget
         * the old bond and let it pair. */
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    /* Flags (3 bytes) + the 128-bit service UUID (18) + the short name (up
     * to 10): the UUID must be in the advertisement itself, since MIDI apps
     * scan for it. The full name goes in the scan response, which scanners
     * ask for and show in place of the short one. */
    struct ble_hs_adv_fields fields = {0};
    const char *name = ble_svc_gap_device_name();
    bool shortened = strcmp(s_short_name, name) != 0;
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &s_svc_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    fields.name = (const uint8_t *)s_short_name;
    fields.name_len = (uint8_t)strlen(s_short_name);
    fields.name_is_complete = !shortened;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising data rejected: %d (short name over 8 characters?)", rc);
        return;
    }
    if (shortened) {
        struct ble_hs_adv_fields rsp = {0};
        rsp.name = (const uint8_t *)name;
        rsp.name_len = (uint8_t)strlen(name);
        rsp.name_is_complete = 1;
        rc = ble_gap_adv_rsp_set_fields(&rsp);
        if (rc != 0) {
            /* Carry on: scanners show the short name instead. */
            ESP_LOGE(TAG, "scan response rejected: %d (name over 29 characters?)", rc);
        }
    }
    struct ble_gap_adv_params params = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
    };
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "could not advertise: %d", rc);
    }
}

static void on_sync(void)
{
    ESP_ERROR_CHECK(ble_hs_util_ensure_addr(0) == 0 ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(ble_hs_id_infer_auto(0, &s_own_addr_type) == 0 ? ESP_OK : ESP_FAIL);
    update_security();
    ESP_LOGI(TAG, "advertising as \"%s\" (\"%s\" in short); %s", ble_svc_gap_device_name(), s_short_name,
             s_has_bonds ? "paired devices only (press the pairing button to add one)"
                         : "nothing paired yet, so any device can connect");
    advertise();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "Bluetooth stack reset (reason %d)", reason);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_midi_init(const char *name, const char *short_name, ble_midi_rx_cb_t rx, void *rx_arg)
{
    if (strlen(short_name) >= sizeof(s_short_name)) {
        ESP_LOGE(TAG, "short name \"%s\" is over 8 characters", short_name);
        return ESP_ERR_INVALID_ARG;
    }
    strcpy(s_short_name, short_name);
    ble_midi_enc_init(&s_enc, emit, NULL);
    ble_midi_dec_init(&s_dec, dec_out, NULL);
    s_rx = rx;
    s_rx_arg = rx_arg;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        return err;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* "Just works" pairing with bonding. The synth asks every central to pair,
     * so it can tell later which ones it knows. */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    s_default_sec_lvl = ble_hs_cfg.sm_sec_lvl;

    struct ble_npl_eventq *q = nimble_port_get_dflt_eventq();
    ble_npl_event_init(&s_open_ev, window_open, NULL);
    ble_npl_event_init(&s_forget_ev, forget_all, NULL);
    ble_npl_callout_init(&s_window_timer, q, window_close, NULL);
    ble_npl_callout_init(&s_auth_timer, q, auth_timeout, NULL);
    s_events_ready = true;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(s_svcs) != 0 || ble_gatts_add_svcs(s_svcs) != 0) {
        return ESP_FAIL;
    }
    if (ble_svc_gap_device_name_set(name) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

void ble_midi_open_pairing(int seconds)
{
    if (s_events_ready) {
        s_window_seconds = seconds;
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_open_ev);
    }
}

void ble_midi_forget_all(void)
{
    if (s_events_ready) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_forget_ev);
    }
}

ble_midi_status_t ble_midi_status(void)
{
    return (ble_midi_status_t){
        .pairing = s_window_open,
        .connected = s_conn != BLE_HS_CONN_HANDLE_NONE && s_allowed,
        .bonded = s_has_bonds,
    };
}
