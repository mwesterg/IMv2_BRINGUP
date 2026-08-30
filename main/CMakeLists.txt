idf_component_register(SRCS "EthTest.c" "fxl6408.c" "nebulaedge_microsd.c" "ics40618_mic.c" "mic_fft_task.c" "main.c"
                    INCLUDE_DIRS "." "include"
                    REQUIRES esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_sdspi esp_driver_sdmmc fatfs esp_eth esp_netif esp_adc esp-dsp)




