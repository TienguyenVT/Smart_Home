#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "water_data.h"
#include "wifi_manager.h"
#include "water_flow_sensor.h"
#include "pzem004t.h"
#include "mqtt_manager.h"
#include "relay_control.h"
#include "ssd1306.h"

static const char *TAG = "MAIN";

static ssd1306_display_t s_disp;

static const char *mode_to_string(flow_mode_t mode) {
    switch (mode) {
        case FLOW_MODE_CONFIG: return "CONFIG";
        case FLOW_MODE_IDLE:   return "IDLE";
        case FLOW_MODE_ACTIVE: return "ACTIVE";
        case FLOW_MODE_LEAK:   return "LEAK";
        default:               return "UNKNOWN";
    }
}

void monitor_task(void *pvParameters) {
    ESP_LOGI(TAG, "Monitor Task Started...");

    water_sensor_data_t *data = water_data_get();
    EventGroupHandle_t evt = water_data_get_event_group();

    TickType_t last_serial_time = xTaskGetTickCount();
    TickType_t last_mqtt_time = xTaskGetTickCount();

    while (1) {
        xEventGroupWaitBits(evt, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

        TickType_t current_time = xTaskGetTickCount();

        /* Determine intervals based on current mode */
        water_data_lock();
        flow_mode_t current_mode = data->mode;
        water_data_unlock();

        TickType_t serial_interval;
        if (current_mode == FLOW_MODE_CONFIG) {
            serial_interval = pdMS_TO_TICKS(5000);
        } else if (current_mode == FLOW_MODE_IDLE) {
            serial_interval = pdMS_TO_TICKS(10000);
        } else {
            serial_interval = pdMS_TO_TICKS(2000);
        }

        /* MQTT publishes faster (1s) during ACTIVE/LEAK for real-time updates */
        TickType_t mqtt_interval;
        if (current_mode == FLOW_MODE_ACTIVE || current_mode == FLOW_MODE_LEAK) {
            mqtt_interval = pdMS_TO_TICKS(1000);
        } else {
            mqtt_interval = pdMS_TO_TICKS(2000);
        }

        if (current_time - last_serial_time >= serial_interval || last_serial_time == 0) {
            water_data_lock();
            printf("\n========== Water Flow Monitor ==========\n");
            printf("  Mode:    %s\n", mode_to_string(data->mode));
            printf("  MAC:     %s\n", data->mac_address);

            if (data->mode == FLOW_MODE_CONFIG) {
                printf("  Status:  Phat SoftAP '%s'\n", WATER_WIFI_AP_SSID);
                printf("  IP:      192.168.4.1\n");
                printf("  Pass:    %s\n", strlen(WATER_WIFI_AP_PASSWORD) >= 8 ? WATER_WIFI_AP_PASSWORD : "(khong co)");
            } else {
                printf("  --- YF-S201 ---\n");
                printf("  Flow:    %.0f mL/min\n", data->flow_rate);
                printf("  Total:   %.0f mL\n", data->total_volume);
                printf("  Pulses:  %lu\n", data->pulse_count);
                printf("  --- PZEM-004T ---\n");
                printf("  Voltage: %.1f V\n", data->voltage);
                printf("  Current: %.3f A\n", data->current);
                printf("  Power:   %.1f W\n", data->power);
                printf("  Energy:  %.4f kWh\n", data->total_energy_kwh);
                printf("  --- Relay ---\n");
                printf("  State:   %s\n", relay_get_state() ? "ON" : "OFF");
            }
            printf("==========================================\n");
            water_data_unlock();
            last_serial_time = current_time;
        }

        if (current_time - last_mqtt_time >= mqtt_interval) {
            if (current_mode != FLOW_MODE_CONFIG) {
                time_t now = time(NULL);
                struct tm timeinfo;
                localtime_r(&now, &timeinfo);
                char time_str[32];
                strftime(time_str, sizeof(time_str), "%Y-%m-%dT%H:%M:%SZ", &timeinfo);

                char payload[512];
                water_data_lock();
                snprintf(payload, sizeof(payload),
                    "{\"timestamp\":\"%s\",\"mac_address\":\"%s\","
                    "\"voltage\":%.1f,\"current\":%.3f,\"power\":%.1f,\"energy\":%.4f,"
                    "\"flow_rate\":%.0f,\"total_volume\":%.0f,\"pulse_count\":%lu,\"mode\":\"%s\"}",
                    time_str, data->mac_address,
                    data->voltage, data->current, data->power, data->total_energy_kwh,
                    data->flow_rate, data->total_volume, data->pulse_count,
                    mode_to_string(data->mode));
                water_data_unlock();

                mqtt_manager_publish_sensor_data(payload);
            }
            last_mqtt_time = current_time;
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "==========================================");
    ESP_LOGI(TAG, "  Water Flow Sensor - YF-S201 + PZEM-004T");
    ESP_LOGI(TAG, "  ESP32 WiFi Config via Web Portal");
    ESP_LOGI(TAG, "  MQTT: HiveMQ Cloud");
    ESP_LOGI(TAG, "==========================================");

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    water_data_init();

    ESP_LOGI(TAG, "Khoi dong WiFi Provisioning...");
    wifi_manager_init();

    water_flow_sensor_init();
    pzem004t_init();

    esp_err_t err = ssd1306_display_init(&s_disp);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SSD1306 display init failed: %s", esp_err_to_name(err));
    } else {
        xTaskCreate(ssd1306_display_task, SSD1306_DISPLAY_TASK_NAME,
                     SSD1306_DISPLAY_TASK_STACK, &s_disp,
                     SSD1306_DISPLAY_TASK_PRIO, NULL);
    }

    xTaskCreate(water_flow_sensor_task, "water_flow_task", 4096, NULL, 5, NULL);
    xTaskCreate(pzem004t_task,          "pzem_task",       4096, NULL, 5, NULL);
    xTaskCreate(monitor_task,          "monitor_task",    4096, NULL, 3, NULL);

    ESP_LOGI(TAG, "System started. Mo trinh duyet vao 192.168.4.1 de cau hinh WiFi!");
}
