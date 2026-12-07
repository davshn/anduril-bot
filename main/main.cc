#include <esp_log.h>
#include <esp_err.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <driver/gpio.h>
#include <esp_event.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "application.h"
#ifdef CONFIG_NARSIL_HEAD_LINK
#include "narsil/head_link.h"
#endif
#ifdef CONFIG_NARSIL_HEAD_LIGHT
#include "narsil/head_light.h"
#endif
#ifdef CONFIG_NARSIL_WEBOS_TV
#include "narsil/webos_tv.h"
#endif
#ifdef CONFIG_NARSIL_GITHUB
#include "narsil/github_client.h"
#endif
#ifdef CONFIG_NARSIL_CALENDAR
#include "narsil/calendar_client.h"
#endif
#ifdef CONFIG_NARSIL_ALARMS
#include "narsil/alarms.h"
#endif

#define TAG "main"

extern "C" void app_main(void)
{
    // Initialize NVS flash for WiFi configuration
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS flash to fix corruption");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // Initialize and run the application
    auto& app = Application::GetInstance();
#ifdef CONFIG_NARSIL_HEAD_LINK
    StartHeadLink();
#endif
#ifdef CONFIG_NARSIL_HEAD_LIGHT
    StartHeadLight();
#endif
#ifdef CONFIG_NARSIL_WEBOS_TV
    StartWebOsTv();
#endif
#ifdef CONFIG_NARSIL_GITHUB
    github_tab::StartGitHub();
#endif
#ifdef CONFIG_NARSIL_CALENDAR
    calendar_tab::StartCalendar();
#endif
#ifdef CONFIG_NARSIL_ALARMS
    StartAlarms();
#endif
    app.Initialize();
    app.Run();  // This function runs the main event loop and never returns
}
