#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_err.h"
#include "nebulaedge_microsd.h"

static const char *TAG = "main_test";

void app_main(void)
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

