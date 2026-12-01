#include "narsil/narsil_network.h"

#include <esp_netif.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

bool NarsilNetworkReady() {
    esp_netif_t* netif = esp_netif_get_default_netif();
    if (netif == nullptr || !esp_netif_is_netif_up(netif)) {
        return false;
    }
    esp_netif_ip_info_t info = {};
    return esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0;
}

uint32_t NarsilSubnetBroadcast() {
    if (!NarsilNetworkReady()) {
        return 0;
    }
    esp_netif_ip_info_t info = {};
    if (esp_netif_get_ip_info(esp_netif_get_default_netif(), &info) != ESP_OK ||
        info.netmask.addr == 0) {
        return 0;
    }
    return info.ip.addr | ~info.netmask.addr;
}

void NarsilWaitForNetwork() {
    while (!NarsilNetworkReady()) {
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
