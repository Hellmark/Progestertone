#include "knobs.h"

#include <stdlib.h>
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "perform.h"

#define MOVE_THRESHOLD 40    /* out of 4095 */
#define SMOOTHING      0.15f /* share of each new reading taken in */

static const char *TAG = "knobs";

typedef struct {
    adc_channel_t channel;
    float smooth;
    int applied; /* value last passed on; far off at first so a turn always counts */
} knob_t;

static adc_oneshot_unit_handle_t s_adc;
static knob_t s_knobs[SYNTH_KNOB_COUNT];

esp_err_t knobs_init(const int gpios[3])
{
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    esp_err_t err = adc_oneshot_new_unit(&unit, &s_adc);
    if (err != ESP_OK) {
        return err;
    }
    const adc_oneshot_chan_cfg_t chan = {
        .atten = ADC_ATTEN_DB_12, /* the whole 0-3.3 V sweep of a pot across 3V3 and GND */
        .bitwidth = ADC_BITWIDTH_12,
    };
    for (int i = 0; i < SYNTH_KNOB_COUNT; i++) {
        adc_unit_t unit_id;
        err = adc_oneshot_io_to_channel(gpios[i], &unit_id, &s_knobs[i].channel);
        if (err == ESP_OK && unit_id != ADC_UNIT_1) {
            err = ESP_ERR_INVALID_ARG;
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "GPIO%d isn't an ADC1 pin (use GPIO1-10)", gpios[i]);
            return err;
        }
        err = adc_oneshot_config_channel(s_adc, s_knobs[i].channel, &chan);
        if (err != ESP_OK) {
            return err;
        }
        int raw = 0;
        adc_oneshot_read(s_adc, s_knobs[i].channel, &raw);
        s_knobs[i].smooth = (float)raw;
        s_knobs[i].applied = -1000;
    }
    ESP_LOGI(TAG, "knobs: duty GPIO%d, decay GPIO%d, vibrato GPIO%d", gpios[0], gpios[1], gpios[2]);
    return ESP_OK;
}

void knobs_poll(void)
{
    if (!s_adc) {
        return;
    }
    for (int i = 0; i < SYNTH_KNOB_COUNT; i++) {
        knob_t *k = &s_knobs[i];
        int raw;
        if (adc_oneshot_read(s_adc, k->channel, &raw) != ESP_OK) {
            continue;
        }
        k->smooth += SMOOTHING * ((float)raw - k->smooth);
        int value = (int)k->smooth;
        if (abs(value - k->applied) > MOVE_THRESHOLD && perform_knob(i, value)) {
            k->applied = value; /* a full queue: tried again next time round */
        }
    }
}
