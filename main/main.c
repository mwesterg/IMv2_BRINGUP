#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_err.h"
#include "driver/gpio.h"
#include "nebulaedge_microsd.h"
#include "EthTest.h"
#include "mic_fft_task.h"
#include "freertos/FreeRTOS.h"

/* Force linker to extract nebulaedge_microsd.c.obj from libmain.a when sdTest() is unused */
extern esp_err_t __wrap_gpio_set_level(gpio_num_t gpio_num, uint32_t level);
void * const __wrap_gpio_ref = (void *)&__wrap_gpio_set_level;

static const char *TAG = "main_test";


void app_main(void)
{
    // sdTest();

    ESP_LOGI(TAG, "Starting Ethernet Test...");
    EthTest();

    // ESP_LOGI(TAG, "Starting ICS40618 Mic FFT Task...");
    // mic_fft_task_start(16000, 512);

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

}


