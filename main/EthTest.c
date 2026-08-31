/*
 * KSZ8851SNL Ethernet Test for ESP-IDF
 *
 * This application initializes an ESP32 with a KSZ8851SNL SPI Ethernet controller,
 * connects to a router, and obtains an IP address via DHCP.
 *
 * This serves as a basic hardware and connectivity test.
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif.h"
#include "esp_eth.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_mac_ksz8851snl.h"
#include "esp_eth_phy_ksz8851snl.h"
#include "esp_event.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "sdkconfig.h"

static const char *TAG = "ETH_TEST";

// --- Pin & Hardware Configuration ---
#define ETH_SPI_HOST        SPI2_HOST
#define PIN_ETH_MISO        GPIO_NUM_15
#define PIN_ETH_MOSI        GPIO_NUM_17
#define PIN_ETH_SCLK        GPIO_NUM_16
#define PIN_ETH_CS          GPIO_NUM_7
#define PIN_ETH_INT         GPIO_NUM_18
#define PIN_ETH_RST         GPIO_NUM_46  // Set to -1 if not used

#define ETH_SPI_CLOCK_MHZ   12
#define ETH_PHY_ADDR        1

// --- Function Prototypes ---
static void eth_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
static void got_ip_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data);

void EthTest(void)
{
    // 1. Initialize TCP/IP network interface (LWIP)
    ESP_ERROR_CHECK(esp_netif_init());

    // 2. Create the default event loop
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // 3. Create default network interface instance for Ethernet
    esp_netif_config_t cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *eth_netif = esp_netif_new(&cfg);

    // 3.5 Install GPIO ISR service (required for SPI Ethernet interrupt pin handling)
    esp_err_t isr_ret = gpio_install_isr_service(0);
    if (isr_ret != ESP_OK && isr_ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "GPIO ISR service install failed: %s", esp_err_to_name(isr_ret));
    }

    // 4. Initialize SPI bus
    spi_bus_config_t buscfg = {
        .miso_io_num = PIN_ETH_MISO,
        .mosi_io_num = PIN_ETH_MOSI,
        .sclk_io_num = PIN_ETH_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(ETH_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));

    // 5. Configure the Ethernet MAC and PHY
    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = ETH_PHY_ADDR;
    phy_config.reset_gpio_num = PIN_ETH_RST;  // GPIO 46 releases KSZ8851SNL hardware reset

    // Configure SPI device for KSZ8851SNL
    spi_device_interface_config_t devcfg = {
        .mode = 0,
        .clock_speed_hz = ETH_SPI_CLOCK_MHZ * 1000 * 1000,
        .spics_io_num = PIN_ETH_CS,
        .queue_size = 20
    };

    eth_ksz8851snl_config_t ksz8851snl_config = ETH_KSZ8851SNL_DEFAULT_CONFIG(ETH_SPI_HOST, &devcfg);
    ksz8851snl_config.int_gpio_num = -1;     // Set to -1 for polling mode (bypasses INT pin)
    ksz8851snl_config.poll_period_ms = 50;   // Poll link/RX state every 50ms

    // Create MAC instance
    esp_eth_mac_t *mac = esp_eth_mac_new_ksz8851snl(&ksz8851snl_config, &mac_config);
    // Create PHY instance
    esp_eth_phy_t *phy = esp_eth_phy_new_ksz8851snl(&phy_config);

    // 6. Install Ethernet driver
    esp_eth_config_t config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&config, &eth_handle));

    // 7. Attach Ethernet driver to TCP/IP stack
    ESP_ERROR_CHECK(esp_netif_attach(eth_netif, esp_eth_new_netif_glue(eth_handle)));

    // 8. Register event handlers for Ethernet connection
    ESP_ERROR_CHECK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, &eth_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, &got_ip_event_handler, NULL));

    // 9. Start the Ethernet driver state machine
    ESP_ERROR_CHECK(esp_eth_start(eth_handle));

    // 10. Spawn diagnostic monitoring task to report PHY status every 3 seconds
    xTaskCreate(eth_monitor_task, "eth_monitor", 3072, eth_handle, 5, NULL);

    ESP_LOGI(TAG, "Ethernet Test Initialized. Waiting for connection...");
}

static void eth_monitor_task(void *pvParameters)
{
    esp_eth_handle_t eth_handle = (esp_eth_handle_t)pvParameters;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(3000));
        uint32_t bmsr = 0, bmcr = 0, phyid1 = 0, phyid2 = 0;
        esp_eth_phy_reg_rw_data_t rw;

        rw.reg_addr = 0x00; // BMCR
        rw.reg_value_p = &bmcr;
        esp_eth_ioctl(eth_handle, ETH_CMD_READ_PHY_REG, &rw);

        rw.reg_addr = 0x01; // BMSR
        rw.reg_value_p = &bmsr;
        esp_eth_ioctl(eth_handle, ETH_CMD_READ_PHY_REG, &rw);

        rw.reg_addr = 0x02; // PHYID1
        rw.reg_value_p = &phyid1;
        esp_eth_ioctl(eth_handle, ETH_CMD_READ_PHY_REG, &rw);

        rw.reg_addr = 0x03; // PHYID2
        rw.reg_value_p = &phyid2;
        esp_eth_ioctl(eth_handle, ETH_CMD_READ_PHY_REG, &rw);

        ESP_LOGI(TAG, "[PHY DIAG] BMCR=0x%04" PRIx32 " BMSR=0x%04" PRIx32 " (LinkStatus=%d AutoNegoComp=%d) PHYID=0x%04" PRIx32 ":0x%04" PRIx32,
                 bmcr, bmsr, (bmsr & (1 << 2)) ? 1 : 0, (bmsr & (1 << 5)) ? 1 : 0, phyid1, phyid2);
    }
}

/**
 * @brief Event handler for Ethernet events
 */
static void eth_event_handler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data)
{
    uint8_t mac_addr[6] = {0};
    /* we can get the ethernet driver handle from event data */
    esp_eth_handle_t eth_handle = *(esp_eth_handle_t *)event_data;

    switch (event_id) {
    case ETHERNET_EVENT_CONNECTED:
        esp_eth_ioctl(eth_handle, ETH_CMD_G_MAC_ADDR, mac_addr);
        ESP_LOGI(TAG, "Ethernet Link Up");
        ESP_LOGI(TAG, "Ethernet HW Addr %02x:%02x:%02x:%02x:%02x:%02x",
                 mac_addr[0], mac_addr[1], mac_addr[2], mac_addr[3], mac_addr[4], mac_addr[5]);
        break;
    case ETHERNET_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "Ethernet Link Down");
        break;
    case ETHERNET_EVENT_START:
        ESP_LOGI(TAG, "Ethernet Started");
        break;
    case ETHERNET_EVENT_STOP:
        ESP_LOGI(TAG, "Ethernet Stopped");
        break;
    default:
        break;
    }
}

/**
 * @brief Event handler for IP_EVENT_ETH_GOT_IP
 */
static void got_ip_event_handler(void *arg, esp_event_base_t event_base,
                                 int32_t event_id, void *event_data)
{
    ip_event_got_ip_t *event = (ip_event_got_ip_t *) event_data;
    const esp_netif_ip_info_t *ip_info = &event->ip_info;

    ESP_LOGI(TAG, "Ethernet Got IP Address");
    ESP_LOGI(TAG, "~~~~~~~~~~~");
    ESP_LOGI(TAG, "ETH IP: " IPSTR, IP2STR(&ip_info->ip));
    ESP_LOGI(TAG, "ETH MASK: " IPSTR, IP2STR(&ip_info->netmask));
    ESP_LOGI(TAG, "ETH GW: " IPSTR, IP2STR(&ip_info->gw));
    ESP_LOGI(TAG, "~~~~~~~~~~~");
    ESP_LOGI(TAG, "TEST SUCCESSFUL!");
}
