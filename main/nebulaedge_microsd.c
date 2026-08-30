/* Componente encargado de gestión de tarjetas SD. Montar, desmontar y escritura. 
 * Script modular que debería ser fácil de testear por separado. 
 *
 * Dependencias: 
 * - esp_driver_sdspi 
 * - fatfs 
 * - fxl6408 (IO Extender)
 */

#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "esp_vfs_fat.h"
#include "esp_err.h"
#include "fxl6408.h"

#define PIN_NUM_MOSI                        GPIO_NUM_21
#define PIN_NUM_CLK                         GPIO_NUM_38
#define PIN_NUM_MISO                        GPIO_NUM_47
#define GPIO_EXTENDER_BASE                  100                 // Base para pines virtuales del extensor IO (FXL6408)
#define FXL_CS_PIN                          0                   // FXL6508 IO0 para CS
#define FORMAT_IF_MOUNT_FAILED              true
#define SD_NEAR_FULL_THRESHOLD_BYTES        (128ULL * 1024 * 1000)

#define VIRTUAL_GPIO_NUM(n)                     ((gpio_num_t)(GPIO_EXTENDER_BASE + (n)))

static sdmmc_card_t *card = NULL;
static sdmmc_host_t host;
static bool s_spi_bus_inited = false;
static bool s_sd_mounted = false;
static fxl6408_handle_t s_fxl_dev = NULL;
static const char *TAG = "nebulaedge_microsd";



/*
    * Función wrapper del linker para gpio_set_level.
    * EN el CMAKE de este proyecto se ha definido la opción -Wl,--wrap=gpio_set_level
    * Esto hace que todas las llamadas a gpio_set_level() se redirijan a __wrap_gpio_set_level().
    * La función __wrap_gpio_set_level() puede decidir si llama a la función real __real_gpio_set_level() o hace otra cosa.
    * En este caso, si el número de GPIO es > 99, (100 + n) corresponde al pin n del extensor IO FXL6408, y se llama a fxl6408_set_output() para manejar el pin virtual.
    * Si el número de GPIO es <= 99, se llama a la función real __real_gpio_set_level() para manejar el pin físico.
*/


/* Declaración de la función real de ESP-IDF */
esp_err_t __real_gpio_set_level(gpio_num_t gpio_num, uint32_t level);

/* Función wrapper del linker para gpio_set_level.
 * Cuando el número de GPIO es > 99, (100 + n) corresponde al pin n del extensor IO FXL6408.
 */
esp_err_t __attribute__((used)) __wrap_gpio_set_level(gpio_num_t gpio_num, uint32_t level)
{
    if ((int)gpio_num > 99) {
        uint8_t pin = (uint8_t)((int)gpio_num - GPIO_EXTENDER_BASE);
        ESP_LOGD(TAG, "__wrap_gpio_set_level called for virtual pin %d (FXL6408 IO%d) -> level %ld",
                 (int)gpio_num, pin, (long)level);
        if (s_fxl_dev) {
            esp_err_t err = fxl6408_set_output(s_fxl_dev, pin, level != 0);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to set FXL6408 pin %d state to %ld: %s", pin, (long)level, esp_err_to_name(err));
            }
            // vTaskDelay(pdMS_TO_TICKS(1)); // Small delay to ensure the level is set before returning
            return err;
        }
        ESP_LOGE(TAG, "Cannot set FXL6408 pin %d: device handle is NULL", pin);
        return ESP_ERR_INVALID_STATE;
    }
    return __real_gpio_set_level(gpio_num, level);
}

/* Responde si la sd está montada o no. */
bool is_sd_mounted(void) {
    return s_sd_mounted;
}


/* Monta la tarjeta SD en /sdcard asignando recursos correspondientes. */
esp_err_t mount_sd(void) {
    esp_err_t ret;

    if (s_sd_mounted) {
        ESP_LOGI(TAG, "Filesystem already mounted");
        return ESP_OK;
    }

    // Esperar a que la tarjeta SD estabilice su alimentación eléctrica tras el encendido
    vTaskDelay(pdMS_TO_TICKS(300));

    // Inicializar extensor IO (FXL6408/FXL6508) si no ha sido creado
    if (s_fxl_dev == NULL) {
        s_fxl_dev = fxl6408_init();
        if (s_fxl_dev == NULL) {
            ESP_LOGE(TAG, "Failed to initialize FXL6408 IO extender");
            return ESP_FAIL;
        }
    }

    // Configurar el pin CS en el extensor IO (IO0) y los pines IO 4, 6 y 7 como salidas en HIGH para desactivar otros dispositivos SPI
    const uint8_t fxl_output_high_pins[] = {FXL_CS_PIN, 4, 6, 7};
    for (size_t i = 0; i < sizeof(fxl_output_high_pins) / sizeof(fxl_output_high_pins[0]); i++) {
        uint8_t pin = fxl_output_high_pins[i];
        ret = fxl6408_config_output(s_fxl_dev, pin, true, false);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to configure FXL6408 pin %d as output high: %s", pin, esp_err_to_name(ret));
            return ret;
        }
    }

    host = (sdmmc_host_t)SDSPI_HOST_DEFAULT();
    host.slot = SPI3_HOST;
    host.max_freq_khz = 4000;

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = PIN_NUM_MISO,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4000,
    };

    // Inicializar el bus SPI
    if (!s_spi_bus_inited) {
        ret = spi_bus_initialize(host.slot, &bus_cfg, SDSPI_DEFAULT_DMA);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize SPI bus: %s", esp_err_to_name(ret));
            return ret;
        }
        s_spi_bus_inited = true;

        // Activar pull-ups internos en los pines SPI
        gpio_set_pull_mode(PIN_NUM_MISO, GPIO_PULLUP_ONLY);
        gpio_set_pull_mode(PIN_NUM_MOSI, GPIO_PULLUP_ONLY);
        gpio_set_pull_mode(PIN_NUM_CLK, GPIO_PULLUP_ONLY);
    }

    // Configuración del dispositivo SPI para la tarjeta SD
    // Asignamos GPIO (100 + FXL_CS_PIN) para que __wrap_gpio_set_level gestione el pin CS vía FXL6408
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = VIRTUAL_GPIO_NUM(FXL_CS_PIN);
    slot_config.host_id = host.slot;

    // Opciones para el sistema de archivos
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = FORMAT_IF_MOUNT_FAILED,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024
    };

    // Montar sistema de archivos en /sdcard
    ret = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot_config, &mount_config, &card);
    if (ret != ESP_OK) {
        spi_bus_free(host.slot);
        s_spi_bus_inited = false;
        card = NULL;
        ESP_LOGE(TAG, "Failed to mount filesystem on /sdcard: %s (0x%x)", esp_err_to_name(ret), ret);
        return ret;
    }

    s_sd_mounted = true;
    ESP_LOGI(TAG, "SDCARD mounted successfully on /sdcard");
    return ESP_OK;
}

/* Formatea la tarjeta SD montada en /sdcard. */
esp_err_t format_sd(void) {
    esp_err_t ret;

    if (!s_sd_mounted) {
        ret = mount_sd();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Cannot format SD: mount failed: %s", esp_err_to_name(ret));
            return ret;
        }
    }

    ret = esp_vfs_fat_sdcard_format("/sdcard", card);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to format SD card: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SD card formatted successfully");
    return ESP_OK;
}

/* Verifica espacio libre y formatea preventivamente si queda muy poco. */
esp_err_t format_sd_if_no_space(void) {
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;

    esp_err_t ret = esp_vfs_fat_info("/sdcard", &total_bytes, &free_bytes);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Cannot query SD free space: %s", esp_err_to_name(ret));
        return ESP_OK;
    }

    if (free_bytes > SD_NEAR_FULL_THRESHOLD_BYTES) {
        return ESP_OK;
    }

    ESP_LOGW(TAG,
             "SD near full: free=%u bytes (threshold=%u). Formatting card.",
             (unsigned)free_bytes,
             (unsigned)SD_NEAR_FULL_THRESHOLD_BYTES);

    ret = format_sd();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to format SD card: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SD formatted");
    return ESP_OK;
}

/* Desmonta la tarjeta SD y libera recursos asociados. */
esp_err_t unmount_sd(void) {
    esp_err_t ret = ESP_OK;

    if (!s_sd_mounted && !s_spi_bus_inited) {
        ESP_LOGI(TAG, "Filesystem already unmounted");
        return ESP_OK;
    }

    if (s_sd_mounted) {
        // Desmontar el sistema de archivos
        esp_vfs_fat_sdcard_unmount("/sdcard", card);
        s_sd_mounted = false;
        card = NULL;
        ESP_LOGI(TAG, "Filesystem unmounted");
    }

    if (s_spi_bus_inited) {
        // Liberar el bus SPI
        ret = spi_bus_free(host.slot);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to free SPI bus: %s", esp_err_to_name(ret));
            return ret;
        }
        s_spi_bus_inited = false;
    }

    return ESP_OK;
}

void sdTest(void)
{
    ESP_LOGI(TAG, "=== Starting nebulaedge_microsd library test ===");

    // 1. Mount SD card
    ESP_LOGI(TAG, "Testing mount_sd()...");
    esp_err_t ret = mount_sd();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "mount_sd() failed with code: %s", esp_err_to_name(ret));
        return;
    }

    if (!is_sd_mounted()) {
        ESP_LOGE(TAG, "is_sd_mounted() returned false after successful mount_sd()");
        return;
    }
    ESP_LOGI(TAG, "SD card successfully mounted!");

    // 2. Test File Write
    const char *test_file_path = "/sdcard/test_nebula.txt";
    const char *test_data = "Hello, Nebula MicroSD driver test!";
    ESP_LOGI(TAG, "Testing file write to %s...", test_file_path);

    FILE *f = fopen(test_file_path, "w");
    if (f == NULL) {
        ESP_LOGE(TAG, "Failed to open file for writing");
    } else {
        fprintf(f, "%s\n", test_data);
        fclose(f);
        ESP_LOGI(TAG, "File written successfully.");
    }

    // 3. Test File Read
    ESP_LOGI(TAG, "Testing file read from %s...", test_file_path);
    f = fopen(test_file_path, "r");
    if (f == NULL) {
        ESP_LOGE(TAG, "Failed to open file for reading");
    } else {
        char buf[64] = {0};
        if (fgets(buf, sizeof(buf), f) != NULL) {
            buf[strcspn(buf, "\r\n")] = 0;
            ESP_LOGI(TAG, "Read data: '%s'", buf);
            if (strcmp(buf, test_data) == 0) {
                ESP_LOGI(TAG, "Data integrity verified!");
            } else {
                ESP_LOGE(TAG, "Data mismatch! Expected '%s', got '%s'", test_data, buf);
            }
        } else {
            ESP_LOGE(TAG, "Failed to read from file");
        }
        fclose(f);
    }

    // 4. Test format_sd_if_no_space
    ESP_LOGI(TAG, "Testing format_sd_if_no_space()...");
    ret = format_sd_if_no_space();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "format_sd_if_no_space() returned error: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGI(TAG, "format_sd_if_no_space() check completed successfully.");
    }

    // 5. Test Unmount
    ESP_LOGI(TAG, "Testing unmount_sd()...");
    ret = unmount_sd();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "unmount_sd() failed with code: %s", esp_err_to_name(ret));
    } else {
        if (is_sd_mounted()) {
            ESP_LOGE(TAG, "is_sd_mounted() returned true after unmount_sd()");
        } else {
            ESP_LOGI(TAG, "SD card successfully unmounted!");
        }
    }

    ESP_LOGI(TAG, "=== nebulaedge_microsd library test finished ===");
}