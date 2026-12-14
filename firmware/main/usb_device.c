/* USB device: MIDI in from a computer, and the synth's sound as a USB
 * audio input (see usb_device.h).
 *
 * The sound input is The_SynthNES's (firmware/The_SynthNES/usb_audio.cpp),
 * moved from Adafruit TinyUSB to esp_tinyusb: a USB Audio Class 1 device,
 * so it needs no driver anywhere. One line-level input, mono, 24-bit,
 * 48 kHz, over an asynchronous isochronous endpoint. The audio task on
 * core 1 puts every sample it renders into a ring; the USB task on core 0
 * sends one packet per 1 ms frame, normally 48 samples. The synth's clock
 * and the computer's never match exactly, so a packet carries 47 or 49
 * samples when the ring drifts more than 1 ms from 4 ms full. (Core 1
 * renders in bursts of 64 samples, hence the margins.)
 *
 * TinyUSB has no UAC1 class, so this file holds a small class driver of
 * its own, plugged in through usbd_app_driver_get_cb(). MIDI is TinyUSB's
 * own class. */
#include "usb_device.h"

#include <string.h>
#include "esp_log.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "device/usbd_pvt.h"
#include "usb_midi_packet.h"

#define USB_TASK_PRIORITY 15 /* above the MIDI task: a late packet is a gap in the recording */
#define USB_TASK_CORE     0
#define USB_TASK_STACK    4096

/* 0x303A is Espressif's vendor ID; 0x4008 is the product ID esp_tinyusb
 * gives a MIDI device by default. */
#define USB_VID 0x303A
#define USB_PID 0x4008

static const char *TAG = "usb_dev";

/* ---- interfaces, endpoints and descriptors -------------------------- */

enum { ITF_AUDIO_CONTROL, ITF_AUDIO_STREAMING, ITF_MIDI_CONTROL, ITF_MIDI_STREAMING, ITF_COUNT };

#define EP_MIDI_OUT 0x01
#define EP_MIDI_IN  0x81
#define EP_AUDIO_IN 0x82
#define STR_NAME    1
#define STR_MAKER   2

#define SAMPLES_PER_MS 48
#define MAX_PACKET     ((SAMPLES_PER_MS + 1) * 3) /* 49 samples x 3 bytes */
#define TARGET         (4 * SAMPLES_PER_MS)       /* keep about 4 ms ready */

#define AUDIO_DESC_LEN (8 + 9 + 9 + 12 + 9 + 9 + 9 + 7 + 11 + 9 + 7)
#define CONFIG_LEN     (TUD_CONFIG_DESC_LEN + AUDIO_DESC_LEN + TUD_MIDI_DESC_LEN)

static const tusb_desc_device_t s_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    /* the audio interfaces come as an association */
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MAKER,
    .iProduct = STR_NAME,
    .iSerialNumber = 0,
    .bNumConfigurations = 1,
};

static const uint8_t s_config_desc[] = {
    /* bus powered, 250 mA: the synth, its Bluetooth and the DAC board */
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_LEN, 0x00, 250),

    /* ---- sound input: The_SynthNES's descriptor, byte for byte ---- */
    /* interface association: audio control + audio streaming */
    8, TUSB_DESC_INTERFACE_ASSOCIATION, ITF_AUDIO_CONTROL, 2, 0x01, 0x01, 0x00, 0,
    /* audio control interface */
    9, TUSB_DESC_INTERFACE, ITF_AUDIO_CONTROL, 0, 0, 0x01, 0x01, 0x00, STR_NAME,
    /* AC header: UAC 1.00, total length of the AC class descriptors, one streaming interface */
    9, 0x24, 0x01, 0x00, 0x01, U16_TO_U8S_LE(9 + 12 + 9), 1, ITF_AUDIO_STREAMING,
    /* input terminal 1: line connector, mono */
    12, 0x24, 0x02, 1, U16_TO_U8S_LE(0x0603), 0, 1, U16_TO_U8S_LE(0x0000), 0, 0,
    /* output terminal 2: USB streaming, fed by terminal 1 */
    9, 0x24, 0x03, 2, U16_TO_U8S_LE(0x0101), 0, 1, 0,
    /* audio streaming interface, alternate setting 0: no endpoint (not recording) */
    9, TUSB_DESC_INTERFACE, ITF_AUDIO_STREAMING, 0, 0, 0x01, 0x02, 0x00, 0,
    /* alternate setting 1: one isochronous endpoint */
    9, TUSB_DESC_INTERFACE, ITF_AUDIO_STREAMING, 1, 1, 0x01, 0x02, 0x00, 0,
    /* AS general: linked to terminal 2, PCM */
    7, 0x24, 0x01, 2, 1, U16_TO_U8S_LE(0x0001),
    /* format type I: 1 channel, 3 bytes per sample, 24 bits, one rate: 48 kHz */
    11, 0x24, 0x02, 0x01, 1, 3, 24, 1, 0x80, 0xBB, 0x00,
    /* isochronous IN endpoint, asynchronous, every frame (UAC1 endpoints are 9 bytes) */
    9, TUSB_DESC_ENDPOINT, EP_AUDIO_IN, 0x05, U16_TO_U8S_LE(MAX_PACKET), 1, 0, 0,
    /* class-specific endpoint: no sample rate control, no pitch control */
    7, 0x25, 0x01, 0x00, 0, U16_TO_U8S_LE(0),

    /* ---- MIDI: TinyUSB's own class ---- */
    TUD_MIDI_DESCRIPTOR(ITF_MIDI_CONTROL, STR_NAME, EP_MIDI_OUT, EP_MIDI_IN, 64),
};
_Static_assert(sizeof(s_config_desc) == CONFIG_LEN, "configuration descriptor length");

static const char *s_strings[3] = {
    (const char[]){0x09, 0x04}, /* English (US) */
    NULL,                       /* STR_NAME, set at start */
    "Hellmark",                 /* STR_MAKER */
};

/* ---- MIDI from the computer ----------------------------------------- */

static usb_device_midi_cb_t s_midi_cb;
static void *s_midi_arg;

/* TinyUSB calls this from its task when MIDI packets have arrived. */
void tud_midi_rx_cb(uint8_t itf)
{
    uint8_t pkt[USB_MIDI_PACKET_SIZE];
    while (tud_midi_n_packet_read(itf, pkt)) {
        uint8_t bytes[3];
        int len = usb_midi_packet_decode(pkt, bytes);
        if (len > 0 && s_midi_cb) {
            s_midi_cb(bytes, len, s_midi_arg);
        }
    }
}

/* ---- the sample ring ------------------------------------------------- */

/* Single producer (the audio task, core 1), single consumer (the USB task,
 * core 0). Running counts; a full ring drops new samples: nobody is
 * recording, or the computer has fallen behind. */
#define RING_LEN 1024 /* a power of two */
static int32_t s_ring[RING_LEN];
static uint32_t s_ring_w, s_ring_r;

void usb_audio_push(int32_t sample)
{
    uint32_t w = s_ring_w;
    if (w - __atomic_load_n(&s_ring_r, __ATOMIC_ACQUIRE) >= RING_LEN) {
        return;
    }
    s_ring[w & (RING_LEN - 1)] = sample;
    __atomic_store_n(&s_ring_w, w + 1, __ATOMIC_RELEASE);
}

static uint32_t ring_fill(void)
{
    return __atomic_load_n(&s_ring_w, __ATOMIC_ACQUIRE) - s_ring_r;
}

static void ring_consume(uint32_t n)
{
    __atomic_store_n(&s_ring_r, s_ring_r + n, __ATOMIC_RELEASE);
}

static void ring_clear(void)
{
    __atomic_store_n(&s_ring_r, __atomic_load_n(&s_ring_w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
}

/* ---- streaming ------------------------------------------------------- */

static volatile bool s_streaming;
static uint8_t s_alt;
static bool s_primed; /* the ring has filled to TARGET since streaming began */
static const uint8_t *s_ep_desc; /* our endpoint descriptor, inside the configuration */
static TU_ATTR_ALIGNED(4) uint8_t s_packet[MAX_PACKET];

static uint16_t build_packet(void)
{
    uint32_t fill = ring_fill();
    if (!s_primed && fill >= TARGET) {
        s_primed = true;
    }
    if (!s_primed || fill < SAMPLES_PER_MS - 1) { /* starting, or ran dry: send silence and refill */
        s_primed = false;
        memset(s_packet, 0, SAMPLES_PER_MS * 3);
        return SAMPLES_PER_MS * 3;
    }
    uint32_t n = SAMPLES_PER_MS;
    if (fill > TARGET + SAMPLES_PER_MS) {
        n++; /* synth running fast: catch up */
    } else if (fill < TARGET - SAMPLES_PER_MS) {
        n--; /* synth running slow: let it refill */
    }
    if (n > fill) {
        n = fill;
    }
    uint8_t *p = s_packet;
    for (uint32_t i = 0; i < n; i++) {
        int32_t s = s_ring[(s_ring_r + i) & (RING_LEN - 1)];
        *p++ = (uint8_t)(s >> 8);
        *p++ = (uint8_t)(s >> 16);
        *p++ = (uint8_t)(s >> 24);
    }
    ring_consume(n);
    return (uint16_t)(n * 3);
}

static void send_packet(uint8_t rhport)
{
    uint16_t len = build_packet();
    usbd_edpt_xfer(rhport, EP_AUDIO_IN, s_packet, len, false);
}

static void set_alt(uint8_t rhport, uint8_t alt)
{
    s_alt = alt;
    if (alt == 1 && s_ep_desc) {
        usbd_edpt_iso_activate(rhport, (const tusb_desc_endpoint_t *)s_ep_desc);
        ring_clear(); /* drop whatever sat in the ring while nobody listened */
        s_primed = false;
        s_streaming = true;
        send_packet(rhport);
    } else {
        s_streaming = false; /* the computer stops asking; the last queued packet is dropped */
    }
}

/* ---- the class driver ------------------------------------------------ */

static void ua_init(void) {}

static bool ua_deinit(void)
{
    return true;
}

static void ua_reset(uint8_t rhport)
{
    (void)rhport;
    s_streaming = false;
    s_alt = 0;
}

static uint16_t ua_open(uint8_t rhport, const tusb_desc_interface_t *itf, uint16_t max_len)
{
    /* the MIDI port has an audio control interface too: only take ours */
    TU_VERIFY(itf->bInterfaceClass == TUSB_CLASS_AUDIO && itf->bInterfaceSubClass == 0x01 &&
                  itf->bInterfaceNumber == ITF_AUDIO_CONTROL,
              0);
    const uint8_t *start = (const uint8_t *)itf;
    const uint8_t *end = start + max_len;
    const uint8_t *p = tu_desc_next(start);
    s_ep_desc = NULL;
    while (p < end && p[0]) {
        uint8_t type = tu_desc_type(p);
        if (type == TUSB_DESC_INTERFACE_ASSOCIATION) {
            break;
        }
        if (type == TUSB_DESC_INTERFACE &&
            ((const tusb_desc_interface_t *)p)->bInterfaceNumber != ITF_AUDIO_STREAMING) {
            break;
        }
        if (type == TUSB_DESC_ENDPOINT) {
            s_ep_desc = p;
        }
        p = tu_desc_next(p);
    }
    TU_VERIFY(s_ep_desc, 0);
    TU_VERIFY(usbd_edpt_iso_alloc(rhport, EP_AUDIO_IN, MAX_PACKET), 0);
    return (uint16_t)(p - start);
}

static bool ua_control(uint8_t rhport, uint8_t stage, const tusb_control_request_t *req)
{
    if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD &&
        req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE) {
        uint8_t itf = tu_u16_low(req->wIndex);
        if (req->bRequest == TUSB_REQ_SET_INTERFACE) {
            if (stage == CONTROL_STAGE_SETUP) {
                if (itf == ITF_AUDIO_STREAMING) {
                    set_alt(rhport, (uint8_t)req->wValue);
                }
                tud_control_status(rhport, req);
            }
            return true;
        }
        if (req->bRequest == TUSB_REQ_GET_INTERFACE) {
            static uint8_t alt;
            if (stage == CONTROL_STAGE_SETUP) {
                alt = (itf == ITF_AUDIO_STREAMING) ? s_alt : 0;
                tud_control_xfer(rhport, req, &alt, 1);
            }
            return true;
        }
        return false;
    }
    /* some hosts set or read the sample rate on the endpoint anyway: 48 kHz is the only one */
    if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
        req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT) {
        static uint8_t freq[3];
        if (stage != CONTROL_STAGE_SETUP) {
            return true;
        }
        if (req->bRequest == 0x81) { /* GET_CUR */
            freq[0] = 0x80;
            freq[1] = 0xBB;
            freq[2] = 0x00;
            return tud_control_xfer(rhport, req, freq, 3);
        }
        if (req->bRequest == 0x01) { /* SET_CUR: ignored */
            return tud_control_xfer(rhport, req, freq, 3);
        }
        return false;
    }
    return false;
}

static bool ua_xfer(uint8_t rhport, uint8_t ep_addr, xfer_result_t result, uint32_t xferred_bytes)
{
    (void)result;
    (void)xferred_bytes;
    if (ep_addr == EP_AUDIO_IN && s_streaming) {
        send_packet(rhport);
    }
    return true;
}

static const usbd_class_driver_t s_uac1_driver = {
    .name = "UAC1",
    .init = ua_init,
    .deinit = ua_deinit,
    .reset = ua_reset,
    .open = ua_open,
    .control_xfer_cb = ua_control,
    .xfer_cb = ua_xfer,
    .xfer_isr = NULL,
    .sof = NULL,
};

const usbd_class_driver_t *usbd_app_driver_get_cb(uint8_t *driver_count)
{
    *driver_count = 1;
    return &s_uac1_driver;
}

/* ---- start ----------------------------------------------------------- */

esp_err_t usb_device_start(const char *name, usb_device_midi_cb_t cb, void *arg)
{
    s_midi_cb = cb;
    s_midi_arg = arg;
    s_strings[STR_NAME] = name;

    tinyusb_config_t cfg = TINYUSB_CONFIG_FULL_SPEED(NULL, NULL);
    cfg.task = TINYUSB_TASK_CUSTOM(USB_TASK_STACK, USB_TASK_PRIORITY, USB_TASK_CORE);
    cfg.descriptor.device = &s_device_desc;
    cfg.descriptor.string = s_strings;
    cfg.descriptor.string_count = 3;
    cfg.descriptor.full_speed_config = s_config_desc;
    esp_err_t err = tinyusb_driver_install(&cfg);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "USB device \"%s\": MIDI in and a sound input, for a computer", name);
    }
    return err;
}

bool usb_device_connected(void)
{
    return tud_mounted() && !tud_suspended();
}
