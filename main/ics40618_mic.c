#include "ics40618_mic.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_adc/adc_continuous.h"
#include "soc/soc_caps.h"

static const char *TAG = "ICS40618_MIC";

static adc_continuous_handle_t s_adc_handle = NULL;
static bool s_is_running = false;
static float s_dc_offset = 2048.0f; // Initial DC bias for 12-bit ADC (~1.65V)

esp_err_t ics40618_mic_init(uint32_t sample_rate_hz)
{
    if (s_adc_handle != NULL) {
        ESP_LOGW(TAG, "ADC continuous handle already initialized");
        return ESP_OK;
    }

    if (sample_rate_hz == 0) {
        sample_rate_hz = ICS40618_DEFAULT_SAMPLE_RATE;
    }

    ESP_LOGI(TAG, "Initializing continuous ADC on GPIO %d (ADC1 CH%d), rate: %lu Hz",
             ICS40618_GPIO_NUM, ICS40618_ADC_CHANNEL, (unsigned long)sample_rate_hz);

    adc_continuous_handle_cfg_t adc_config = {
        .max_store_buf_size = 4096,
        .conv_frame_size = SOC_ADC_DIGI_DATA_BYTES_PER_CONV * 256,
    };

    esp_err_t ret = adc_continuous_new_handle(&adc_config, &s_adc_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create ADC continuous handle: %s", esp_err_to_name(ret));
        return ret;
    }

    adc_digi_pattern_config_t adc_pattern = {
        .atten = ADC_ATTEN_DB_12,
        .channel = ICS40618_ADC_CHANNEL & 0x7,
        .unit = ICS40618_ADC_UNIT,
        .bit_width = SOC_ADC_DIGI_MAX_BITWIDTH,
    };

    adc_continuous_config_t dig_cfg = {
        .pattern_num = 1,
        .adc_pattern = &adc_pattern,
        .sample_freq_hz = sample_rate_hz,
        .conv_mode = ADC_CONV_SINGLE_UNIT_1,
        .format = ADC_DIGI_OUTPUT_FORMAT_TYPE2,
    };

    ret = adc_continuous_config(s_adc_handle, &dig_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure ADC continuous handle: %s", esp_err_to_name(ret));
        // adc_continuous_del_handle(s_adc_handle);
        s_adc_handle = NULL;
        return ret;
    }

    s_dc_offset = 2048.0f;
    s_is_running = false;
    ESP_LOGI(TAG, "ICS40618 mic driver initialized successfully");
    return ESP_OK;
}

esp_err_t ics40618_mic_start(void)
{
    if (s_adc_handle == NULL) {
        ESP_LOGE(TAG, "ADC continuous driver not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (s_is_running) {
        return ESP_OK;
    }

    esp_err_t ret = adc_continuous_start(s_adc_handle);
    if (ret == ESP_OK) {
        s_is_running = true;
        ESP_LOGI(TAG, "ADC continuous sampling started");
    } else {
        ESP_LOGE(TAG, "Failed to start ADC continuous handle: %s", esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t ics40618_mic_stop(void)
{
    if (s_adc_handle == NULL || !s_is_running) {
        return ESP_OK;
    }

    esp_err_t ret = adc_continuous_stop(s_adc_handle);
    if (ret == ESP_OK) {
        s_is_running = false;
        ESP_LOGI(TAG, "ADC continuous sampling stopped");
    } else {
        ESP_LOGE(TAG, "Failed to stop ADC continuous handle: %s", esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t ics40618_mic_read_samples(float *out_buffer, uint32_t num_samples, uint32_t timeout_ms)
{
    if (s_adc_handle == NULL || out_buffer == NULL || num_samples == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_is_running) {
        esp_err_t ret = ics40618_mic_start();
        if (ret != ESP_OK) {
            return ret;
        }
    }

    uint32_t samples_read = 0;
    uint32_t bytes_per_conv = SOC_ADC_DIGI_DATA_BYTES_PER_CONV;
    uint32_t read_bytes_needed = num_samples * bytes_per_conv;

    uint8_t *raw_buf = (uint8_t *)malloc(read_bytes_needed);
    if (raw_buf == NULL) {
        ESP_LOGE(TAG, "Failed to allocate memory for raw ADC read buffer");
        return ESP_ERR_NO_MEM;
    }

    uint32_t out_len = 0;
    esp_err_t ret = adc_continuous_read(s_adc_handle, raw_buf, read_bytes_needed, &out_len, timeout_ms);

    if (ret == ESP_OK || ret == ESP_ERR_TIMEOUT) {
        uint32_t count = out_len / bytes_per_conv;
        for (uint32_t i = 0; i < count && samples_read < num_samples; i++) {
            adc_digi_output_data_t *p = (adc_digi_output_data_t *)&raw_buf[i * bytes_per_conv];
            uint32_t raw_val = p->type2.data;

            // Simple exponential moving average for DC offset tracking
            s_dc_offset += 0.0005f * ((float)raw_val - s_dc_offset);

            // Subtract DC offset and normalize to range [-1.0, 1.0]
            float sample = ((float)raw_val - s_dc_offset) / 2048.0f;

            // Clip sample within [-1.0, 1.0]
            if (sample > 1.0f) sample = 1.0f;
            if (sample < -1.0f) sample = -1.0f;

            out_buffer[samples_read++] = sample;
        }

        // Fill any remaining unread samples with 0.0f if timeout occurred
        while (samples_read < num_samples) {
            out_buffer[samples_read++] = 0.0f;
        }
    }

    free(raw_buf);
    return ret;
}

esp_err_t ics40618_mic_deinit(void)
{
    if (s_adc_handle == NULL) {
        return ESP_OK;
    }

    if (s_is_running) {
        ics40618_mic_stop();
    }

    esp_err_t ret = ESP_OK;//adc_continuous_del_handle(s_adc_handle);
    s_adc_handle = NULL;
    s_is_running = false;
    ESP_LOGI(TAG, "ICS40618 mic driver deinitialized");
    return ret;
}
