#ifndef MIC_FFT_TASK_H
#define MIC_FFT_TASK_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Default parameters for FFT task
 */
#define MIC_FFT_DEFAULT_SIZE 512

/**
 * @brief Start the FreeRTOS task that reads mic data, computes FFT via esp_dsp,
 *        and renders the spectrum in terminal using dsps_view.
 *
 * @param sample_rate_hz Audio sample rate in Hz (e.g. 16000)
 * @param fft_size Size of FFT (must be power of 2, e.g. 512, 1024)
 * @return ESP_OK on success, or error code
 */
esp_err_t mic_fft_task_start(uint32_t sample_rate_hz, uint32_t fft_size);

/**
 * @brief Stop the FFT processing task.
 *
 * @return ESP_OK on success, or error code
 */
esp_err_t mic_fft_task_stop(void);

#ifdef __cplusplus
}
#endif

#endif // MIC_FFT_TASK_H
