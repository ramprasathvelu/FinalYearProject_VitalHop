#include "web_ap.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include <stdio.h>

esp_err_t start_web_ap(const char *ssid) {
  const char *tag = "web_ap";
  ESP_RETURN_ON_ERROR(nvs_flash_init(), tag, "NVS");
  ESP_RETURN_ON_ERROR(esp_netif_init(), tag, "network");
  ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), tag, "events");
  if (!esp_netif_create_default_wifi_ap())
    return ESP_FAIL;
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), tag, "Wi-Fi");
  wifi_config_t ap = {.ap = {.password = "VitalHopBench",
                             .channel = 1,
                             .max_connection = 3,
                             .authmode = WIFI_AUTH_WPA2_PSK}};
  snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s", ssid);
  ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), tag, "AP mode");
  ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap), tag, "AP config");
  ESP_RETURN_ON_ERROR(esp_wifi_start(), tag, "AP start");
  printf("%s dashboard http://192.168.4.1/\n", ssid);
  return ESP_OK;
}
