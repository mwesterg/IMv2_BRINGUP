#ifndef ICS40618_MIC_H
#define ICS40618_MIC_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "hal/adc_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Default hardware configuration for ICS40618 on ESP32-S3
 * GPIO 8 maps to ADC1 Channel 7
 */
#define ICS40618_ADC_UNIT        ADC_UNIT_1
#define ICS40618_ADC_CHANNEL     ADC_CHANNEL_7
#define ICS40618_GPIO_NUM        8
#define ICS40618_DEFAULT_SAMPLE_RATE 16000

/**
 * @brief Initialize the ICS40618 microphone ADC continuous driver.
 *
 * Configures ADC1 CH7 on GPIO 8 using DMA continuous mode with 12 dB attenuation.
 *
 * @param sample_rate_hz Desired audio sampling rate in Hz (e.g., 16000 Hz)
 * @return ESP_OK on success, or appropriate error code
 */
esp_err_t ics40618_mic_init(uint32_t sample_rate_hz);

/**
 * @brief Start continuous ADC sampling for the microphone.
 *
 * @return ESP_OK on success, or error code
 */
esp_err_t ics40618_mic_start(void);

/**
 * @brief Stop continuous ADC sampling.
 *
 * @return ESP_OK on success, or error code
 */
esp_err_t ics40618_mic_stop(void);

/**
 * @brief Read audio samples from the microphone ADC buffer.
 *
 * Reads conversion frames, extracts raw 12-bit ADC data (0..4095),
 * removes DC offset (DC bias removal), and normalizes samples to float values [-1.0, 1.0].
 *
 * @param out_buffer Output buffer to store normalized float audio samples
 * @param num_samples Number of samples to read into out_buffer
 * @param timeout_ms Timeout in milliseconds to wait for data
 * @return ESP_OK on success, ESP_ERR_TIMEOUT if timed out, or error code
 */
esp_err_t ics40618_mic_read_samples(float *out_buffer, uint32_t num_samples, uint32_t timeout_ms);

/**
 * @brief Deinitialize and free continuous ADC driver resources.
 *
 * @return ESP_OK on success, or error code
 */
esp_err_t ics40618_mic_deinit(void);

#ifdef __cplusplus
}
#endif

#endif // ICS40618_MIC_H
