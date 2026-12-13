#include "usb_midi_host.h"

#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "usb/usb_host.h"
#include "usb_midi_packet.h"

#define MAX_DEVICES          USB_MIDI_HOST_MAX_DEVICES
#define NAME_LEN             64
#define CLIENT_EVENT_MSGS    8
#define HOST_TASK_PRIORITY   5
#define CLIENT_TASK_PRIORITY 6
#define USB_SUBCLASS_MIDI_STREAMING 0x03
#define OUT_RING_BYTES       256 /* 64 packets waiting per device */

static const char *TAG = "usb_midi";

typedef struct {
    uint8_t addr;               /* bus address; 0 = slot free */
    bool open_pending;
    bool close_pending;
    usb_device_handle_t dev;
    bool claimed;
    uint8_t iface;
    char name[NAME_LEN];        /* USB product name; read under s_out_lock while named */
    bool named;                 /* open and claimed: name may be read */
    uint8_t ep_in;
    usb_transfer_t *xfer;
    bool xfer_busy;

    /* MIDI out (to the device). Everything below is guarded by s_out_lock,
     * since the router task sends while the client task completes. */
    uint8_t ep_out;             /* 0 = the device takes no MIDI */
    uint16_t mps_out;
    usb_transfer_t *out_xfer;
    bool out_ready;             /* open and accepting packets */
    bool out_busy;              /* out_xfer is with the host library */
    uint8_t ring[OUT_RING_BYTES];
    uint16_t ring_head;
    uint16_t ring_len;
} midi_dev_t;

static usb_host_client_handle_t s_client;
static midi_dev_t s_devs[MAX_DEVICES];
static usb_midi_host_rx_cb_t s_cb;
static void *s_cb_arg;
static SemaphoreHandle_t s_out_lock;
static uint32_t s_out_dropped;
static volatile int s_midi_devs; /* devices with their MIDI interface claimed */

/* ---- transfers ---------------------------------------------------- */

static void in_xfer_cb(usb_transfer_t *xfer)
{
    midi_dev_t *d = xfer->context;
    d->xfer_busy = false;

    switch (xfer->status) {
    case USB_TRANSFER_STATUS_COMPLETED: {
        int n = xfer->actual_num_bytes - xfer->actual_num_bytes % USB_MIDI_PACKET_SIZE;
        for (int i = 0; i < n; i += USB_MIDI_PACKET_SIZE) {
            const uint8_t *pkt = xfer->data_buffer + i;
            uint8_t bytes[3];
            int len = usb_midi_packet_decode(pkt, bytes);
            if (len > 0 && s_cb) {
                s_cb((int)(d - s_devs), usb_midi_packet_cable(pkt[0]), bytes, len, s_cb_arg);
            }
        }
        break;
    }
    case USB_TRANSFER_STATUS_NO_DEVICE:
    case USB_TRANSFER_STATUS_CANCELED:
        return; /* the device is going away; the close path cleans up */
    default:
        ESP_LOGW(TAG, "IN transfer on address %d ended with status %d", d->addr, xfer->status);
        if (xfer->status == USB_TRANSFER_STATUS_STALL) {
            usb_host_endpoint_clear(d->dev, d->ep_in);
        }
        break;
    }

    if (!d->close_pending && usb_host_transfer_submit(xfer) == ESP_OK) {
        d->xfer_busy = true;
    }
}

/* Moves waiting packets into the OUT transfer and starts it.
 * Caller holds s_out_lock. */
static void out_kick(midi_dev_t *d)
{
    if (!d->out_ready || d->out_busy || d->ring_len == 0) {
        return;
    }
    int n = d->ring_len < d->mps_out ? d->ring_len : d->mps_out;
    n -= n % USB_MIDI_PACKET_SIZE;
    for (int i = 0; i < n; i++) {
        d->out_xfer->data_buffer[i] = d->ring[(d->ring_head + i) % OUT_RING_BYTES];
    }
    d->out_xfer->num_bytes = n;
    if (usb_host_transfer_submit(d->out_xfer) == ESP_OK) {
        d->ring_head = (uint16_t)((d->ring_head + n) % OUT_RING_BYTES);
        d->ring_len = (uint16_t)(d->ring_len - n);
        d->out_busy = true;
    }
}

static void out_xfer_cb(usb_transfer_t *xfer)
{
    midi_dev_t *d = xfer->context;
    xSemaphoreTake(s_out_lock, portMAX_DELAY);
    d->out_busy = false;
    if (xfer->status == USB_TRANSFER_STATUS_STALL) {
        usb_host_endpoint_clear(d->dev, d->ep_out);
    } else if (xfer->status != USB_TRANSFER_STATUS_COMPLETED &&
               xfer->status != USB_TRANSFER_STATUS_NO_DEVICE &&
               xfer->status != USB_TRANSFER_STATUS_CANCELED) {
        ESP_LOGW(TAG, "OUT transfer on address %d ended with status %d", d->addr, xfer->status);
    }
    out_kick(d);
    xSemaphoreGive(s_out_lock);
}

void usb_midi_host_send(const uint8_t *packets, int num_packets)
{
    if (!s_out_lock) {
        return;
    }
    int bytes = num_packets * USB_MIDI_PACKET_SIZE;
    xSemaphoreTake(s_out_lock, portMAX_DELAY);
    for (int i = 0; i < MAX_DEVICES; i++) {
        midi_dev_t *d = &s_devs[i];
        if (!d->out_ready) {
            continue;
        }
        if (d->ring_len + bytes > OUT_RING_BYTES) {
            s_out_dropped += (uint32_t)num_packets;
            continue;
        }
        for (int b = 0; b < bytes; b++) {
            d->ring[(d->ring_head + d->ring_len + b) % OUT_RING_BYTES] = packets[b];
        }
        d->ring_len = (uint16_t)(d->ring_len + bytes);
        out_kick(d);
    }
    xSemaphoreGive(s_out_lock);
}

/* ---- opening and closing devices ---------------------------------- */

/* The product name, in ASCII ('?' for anything else). */
static void read_product(midi_dev_t *d)
{
    d->name[0] = '\0';
    usb_device_info_t info;
    if (usb_host_device_info(d->dev, &info) != ESP_OK || !info.str_desc_product) {
        return;
    }
    const usb_str_desc_t *s = info.str_desc_product;
    int chars = (s->bLength - 2) / 2;
    int n = 0;
    for (int i = 0; i < chars && n < NAME_LEN - 1; i++) {
        uint16_t c = s->wData[i];
        d->name[n++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    d->name[n] = '\0';
    ESP_LOGI(TAG, "address %d: %s", d->addr, d->name);
}

typedef struct {
    uint8_t iface;
    uint8_t alt;
    uint8_t ep_in;      /* 0 = none */
    uint16_t mps_in;
    uint8_t ep_out;     /* 0 = none */
    uint16_t mps_out;
} midi_eps_t;

/* Finds the first MIDI Streaming interface and its first IN and OUT
 * endpoints (bulk, or interrupt on a few odd devices). */
static bool find_midi_eps(const usb_config_desc_t *cfg, midi_eps_t *eps)
{
    int offset = 0;
    const usb_standard_desc_t *desc = (const usb_standard_desc_t *)cfg;
    bool found = false;
    bool in_midi_iface = false;
    memset(eps, 0, sizeof(*eps));

    while ((desc = usb_parse_next_descriptor(desc, cfg->wTotalLength, &offset)) != NULL) {
        if (desc->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            if (found) {
                break; /* only the first MIDI Streaming interface */
            }
            const usb_intf_desc_t *intf = (const usb_intf_desc_t *)desc;
            in_midi_iface = intf->bInterfaceClass == USB_CLASS_AUDIO &&
                            intf->bInterfaceSubClass == USB_SUBCLASS_MIDI_STREAMING;
            if (in_midi_iface) {
                found = true;
                eps->iface = intf->bInterfaceNumber;
                eps->alt = intf->bAlternateSetting;
            }
        } else if (in_midi_iface && desc->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            const usb_ep_desc_t *e = (const usb_ep_desc_t *)desc;
            usb_transfer_type_t type = USB_EP_DESC_GET_XFERTYPE(e);
            if (type != USB_TRANSFER_TYPE_BULK && type != USB_TRANSFER_TYPE_INTR) {
                continue;
            }
            if (USB_EP_DESC_GET_EP_DIR(e) && eps->ep_in == 0) {
                eps->ep_in = e->bEndpointAddress;
                eps->mps_in = USB_EP_DESC_GET_MPS(e);
            } else if (!USB_EP_DESC_GET_EP_DIR(e) && eps->ep_out == 0) {
                eps->ep_out = e->bEndpointAddress;
                eps->mps_out = USB_EP_DESC_GET_MPS(e);
            }
        }
    }
    return found && (eps->ep_in || eps->ep_out);
}

/* Cancels a transfer that is with the host library and waits for its
 * callback, which clears *busy. */
static void cancel_and_wait(midi_dev_t *d, uint8_t ep, volatile bool *busy)
{
    if (!*busy) {
        return;
    }
    usb_host_endpoint_halt(d->dev, ep);
    usb_host_endpoint_flush(d->dev, ep);
    while (*busy) {
        usb_host_client_handle_events(s_client, pdMS_TO_TICKS(10));
    }
}

static void close_dev(midi_dev_t *d)
{
    /* Stop the router from adding packets first; the lock can't be held
     * while waiting, because the OUT callback takes it too. */
    xSemaphoreTake(s_out_lock, portMAX_DELAY);
    d->out_ready = false;
    d->named = false;
    xSemaphoreGive(s_out_lock);

    cancel_and_wait(d, d->ep_in, (volatile bool *)&d->xfer_busy);
    cancel_and_wait(d, d->ep_out, (volatile bool *)&d->out_busy);
    if (d->claimed) {
        usb_host_interface_release(s_client, d->dev, d->iface);
        s_midi_devs--;
    }
    if (d->xfer) {
        usb_host_transfer_free(d->xfer);
    }
    if (d->out_xfer) {
        usb_host_transfer_free(d->out_xfer);
    }
    if (d->dev) {
        usb_host_device_close(s_client, d->dev);
    }
    memset(d, 0, sizeof(*d));
}

static void open_dev(midi_dev_t *d)
{
    if (usb_host_device_open(s_client, d->addr, &d->dev) != ESP_OK) {
        ESP_LOGW(TAG, "could not open device at address %d", d->addr);
        d->dev = NULL;
        close_dev(d);
        return;
    }

    const usb_config_desc_t *cfg;
    midi_eps_t eps;
    if (usb_host_get_active_config_descriptor(d->dev, &cfg) != ESP_OK || !find_midi_eps(cfg, &eps)) {
        ESP_LOGI(TAG, "address %d is not a MIDI device, ignoring it", d->addr);
        close_dev(d);
        return;
    }
    d->iface = eps.iface;
    read_product(d);

    esp_err_t err = usb_host_interface_claim(s_client, d->dev, d->iface, eps.alt);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "could not claim MIDI interface %d: %s", d->iface, esp_err_to_name(err));
        close_dev(d);
        return;
    }
    d->claimed = true;
    s_midi_devs++;
    xSemaphoreTake(s_out_lock, portMAX_DELAY);
    d->named = true;
    xSemaphoreGive(s_out_lock);

    if (eps.ep_in && eps.mps_in) {
        if (usb_host_transfer_alloc(eps.mps_in, 0, &d->xfer) != ESP_OK) {
            ESP_LOGE(TAG, "out of memory for the IN transfer");
            close_dev(d);
            return;
        }
        d->ep_in = eps.ep_in;
        d->xfer->device_handle = d->dev;
        d->xfer->bEndpointAddress = d->ep_in;
        d->xfer->callback = in_xfer_cb;
        d->xfer->context = d;
        d->xfer->num_bytes = eps.mps_in;
        err = usb_host_transfer_submit(d->xfer);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "could not start reading: %s", esp_err_to_name(err));
            close_dev(d);
            return;
        }
        d->xfer_busy = true;
        ESP_LOGI(TAG, "address %d: MIDI in on endpoint 0x%02x", d->addr, d->ep_in);
    }

    if (eps.ep_out && eps.mps_out >= USB_MIDI_PACKET_SIZE) {
        if (usb_host_transfer_alloc(eps.mps_out, 0, &d->out_xfer) != ESP_OK) {
            ESP_LOGE(TAG, "out of memory for the OUT transfer");
            close_dev(d);
            return;
        }
        d->ep_out = eps.ep_out;
        d->mps_out = eps.mps_out;
        d->out_xfer->device_handle = d->dev;
        d->out_xfer->bEndpointAddress = d->ep_out;
        d->out_xfer->callback = out_xfer_cb;
        d->out_xfer->context = d;
        xSemaphoreTake(s_out_lock, portMAX_DELAY);
        d->ring_head = 0;
        d->ring_len = 0;
        d->out_ready = true;
        xSemaphoreGive(s_out_lock);
        ESP_LOGI(TAG, "address %d: MIDI out on endpoint 0x%02x", d->addr, d->ep_out);
    }
}

/* ---- client task -------------------------------------------------- */

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
    (void)arg;
    switch (msg->event) {
    case USB_HOST_CLIENT_EVENT_NEW_DEV:
        for (int i = 0; i < MAX_DEVICES; i++) {
            if (s_devs[i].addr == 0) {
                s_devs[i].addr = msg->new_dev.address;
                s_devs[i].open_pending = true;
                return;
            }
        }
        ESP_LOGW(TAG, "more than %d devices; ignoring address %d", MAX_DEVICES, msg->new_dev.address);
        break;
    case USB_HOST_CLIENT_EVENT_DEV_GONE:
        for (int i = 0; i < MAX_DEVICES; i++) {
            if (s_devs[i].dev == msg->dev_gone.dev_hdl) {
                s_devs[i].close_pending = true;
                ESP_LOGI(TAG, "address %d unplugged", s_devs[i].addr);
            }
        }
        break;
    default:
        break;
    }
}

static void client_task(void *arg)
{
    const usb_host_client_config_t cfg = {
        .is_synchronous = false,
        .max_num_event_msg = CLIENT_EVENT_MSGS,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = NULL,
        },
    };
    ESP_ERROR_CHECK(usb_host_client_register(&cfg, &s_client));
    xTaskNotifyGive((TaskHandle_t)arg);

    for (;;) {
        usb_host_client_handle_events(s_client, portMAX_DELAY);
        for (int i = 0; i < MAX_DEVICES; i++) {
            midi_dev_t *d = &s_devs[i];
            if (d->close_pending) {
                close_dev(d);
            } else if (d->open_pending) {
                d->open_pending = false;
                open_dev(d);
            }
        }
    }
}

/* ---- host library task -------------------------------------------- */

static void host_task(void *arg)
{
    const usb_host_config_t cfg = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LOWMED,
        .peripheral_map = BIT0,
    };
    ESP_ERROR_CHECK(usb_host_install(&cfg));
    xTaskNotifyGive((TaskHandle_t)arg);

    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

bool usb_midi_host_product(int slot, char *name, int size)
{
    if (slot < 0 || slot >= MAX_DEVICES || size <= 0 || !s_out_lock) {
        return false;
    }
    midi_dev_t *d = &s_devs[slot];
    xSemaphoreTake(s_out_lock, portMAX_DELAY);
    bool named = d->named;
    if (named) {
        strlcpy(name, d->name, size);
    }
    xSemaphoreGive(s_out_lock);
    return named;
}

int usb_midi_host_devices(void)
{
    return s_midi_devs;
}

esp_err_t usb_midi_host_start(usb_midi_host_rx_cb_t cb, void *arg)
{
    s_cb = cb;
    s_cb_arg = arg;
    s_out_lock = xSemaphoreCreateMutex();
    if (!s_out_lock) {
        return ESP_ERR_NO_MEM;
    }
    TaskHandle_t self = xTaskGetCurrentTaskHandle();

    if (xTaskCreatePinnedToCore(host_task, "usb_host", 4096, self, HOST_TASK_PRIORITY, NULL, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    if (xTaskCreatePinnedToCore(client_task, "usb_midi", 4096, self, CLIENT_TASK_PRIORITY, NULL, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    ESP_LOGI(TAG, "USB host ready; plug in a MIDI keyboard");
    return ESP_OK;
}
