#include "mic_fft_task.h"
#include "ics40618_mic.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "dsps_fft2r.h"
#include "dsps_wind.h"
#include "dsps_view.h"

static const char *TAG = "MIC_FFT_TASK";

#define MAX_FFT_SIZE 1024

__attribute__((aligned(16))) static float s_audio_buf[MAX_FFT_SIZE];
__attribute__((aligned(16))) static float s_wind_buf[MAX_FFT_SIZE];
__attribute__((aligned(16))) static float s_fft_input[MAX_FFT_SIZE * 2];
__attribute__((aligned(16))) static float s_spectrum[MAX_FFT_SIZE / 2];

static TaskHandle_t s_task_handle = NULL;
static bool s_task_running = false;
static uint32_t s_fft_size = MIC_FFT_DEFAULT_SIZE;
static uint32_t s_sample_rate = ICS40618_DEFAULT_SAMPLE_RATE;

static void mic_fft_task_loop(void *pvParameters)
{
    ESP_LOGI(TAG, "FFT visualization task started (FFT Size: %lu, Sample Rate: %lu Hz)",
             (unsigned long)s_fft_size, (unsigned long)s_sample_rate);

    // Initialize esp_dsp FFT engine
    esp_err_t ret = dsps_fft2r_init_fc32(NULL, CONFIG_DSP_MAX_FFT_SIZE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize dsps_fft2r_fc32: %d", ret);
        vTaskDelete(NULL);
        return;
    }

    // Initialize Hann window
    dsps_wind_hann_f32(s_wind_buf, s_fft_size);

    // Start microphone ADC continuous capture
    ret = ics40618_mic_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start microphone ADC: %s", esp_err_to_name(ret));
        vTaskDelete(NULL);
        return;
    }

    while (s_task_running) {
        // 1. Read N audio samples from microphone
        ret = ics40618_mic_read_samples(s_audio_buf, s_fft_size, 500);
        if (ret != ESP_OK && ret != ESP_ERR_TIMEOUT) {
            ESP_LOGW(TAG, "Failed to read mic samples: %s", esp_err_to_name(ret));
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        // 2. Apply windowing and prepare interleaved complex input [Re, Im, Re, Im...]
        for (int i = 0; i < s_fft_size; i++) {
            s_fft_input[i * 2 + 0] = s_audio_buf[i] * s_wind_buf[i]; // Windowed Real part
            s_fft_input[i * 2 + 1] = 0.0f;                          // Imaginary part
        }

        // 3. Perform Radix-2 Complex FFT
        dsps_fft2r_fc32(s_fft_input, s_fft_size);

        // 4. Bit reversal permutation
        dsps_bit_rev_fc32(s_fft_input, s_fft_size);

        // 5. Convert complex spectrum to real magnitude spectrum in dB
        uint32_t half_size = s_fft_size / 2;
        for (int i = 0; i < half_size; i++) {
            float re = s_fft_input[i * 2 + 0];
            float im = s_fft_input[i * 2 + 1];
            float power = (re * re + im * im) / (float)s_fft_size;
            float db = 10.0f * log10f(power + 1e-12f);
            s_spectrum[i] = db;
        }

        // 6. Display spectrum via dsps_view in terminal
        printf("\033[2J\033[H"); // Clear screen & reset cursor
        printf("--- ICS40618 Mic Audio FFT Spectrum (%lu Hz, %lu Bins) ---\n",
               (unsigned long)s_sample_rate, (unsigned long)half_size);
        dsps_view(s_spectrum, half_size, 64, 10, -80.0f, 0.0f, '|');
        fflush(stdout);

        // Delay to allow smooth terminal viewing
        vTaskDelay(pdMS_TO_TICKS(250));
    }

    ics40618_mic_stop();
    s_task_handle = NULL;
    vTaskDelete(NULL);
}

esp_err_t mic_fft_task_start(uint32_t sample_rate_hz, uint32_t fft_size)
{
    if (s_task_running) {
        ESP_LOGW(TAG, "Mic FFT task is already running");
        return ESP_OK;
    }

    if (fft_size > MAX_FFT_SIZE || (fft_size & (fft_size - 1)) != 0) {
        ESP_LOGE(TAG, "FFT size must be power of 2 and <= %d", MAX_FFT_SIZE);
        return ESP_ERR_INVALID_ARG;
    }

    s_fft_size = (fft_size > 0) ? fft_size : MIC_FFT_DEFAULT_SIZE;
    s_sample_rate = (sample_rate_hz > 0) ? sample_rate_hz : ICS40618_DEFAULT_SAMPLE_RATE;

    // Initialize ADC driver
    esp_err_t ret = ics40618_mic_init(s_sample_rate);
    if (ret != ESP_OK) {
        return ret;
    }

    s_task_running = true;
    BaseType_t res = xTaskCreate(mic_fft_task_loop, "mic_fft_task", 8192, NULL, 5, &s_task_handle);
    if (res != pdPASS) {
        s_task_running = false;
        ESP_LOGE(TAG, "Failed to create mic_fft_task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t mic_fft_task_stop(void)
{
    if (!s_task_running) {
        return ESP_OK;
    }

    s_task_running = false;
    return ESP_OK;
}
