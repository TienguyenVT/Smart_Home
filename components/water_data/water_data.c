#include "water_data.h"
#include <stdlib.h>

static water_sensor_data_t s_water_data = {
    .flow_rate = 0.0f,
    .total_volume = 0.0f,
    .pulse_count = 0,
    .flow_detected = false,
    .mode = FLOW_MODE_IDLE,
    .voltage = 0.0f,
    .current = 0.0f,
    .power = 0.0f,
    .total_energy_kwh = 0.0f,
    .last_energy_tick_ms = 0,
};

static EventGroupHandle_t s_wifi_event_group = NULL;
static SemaphoreHandle_t  s_data_mutex       = NULL;

water_sensor_data_t *water_data_get(void) {
    return &s_water_data;
}

EventGroupHandle_t water_data_get_event_group(void) {
    return s_wifi_event_group;
}

void water_data_init(void) {
    s_wifi_event_group = xEventGroupCreate();
    s_data_mutex = xSemaphoreCreateMutex();
}

void water_data_lock(void) {
    if (s_data_mutex) {
        xSemaphoreTake(s_data_mutex, portMAX_DELAY);
    }
}

void water_data_unlock(void) {
    if (s_data_mutex) {
        xSemaphoreGive(s_data_mutex);
    }
}

void water_data_update_energy(int64_t current_tick_ms) {
    if (s_water_data.last_energy_tick_ms == 0) {
        s_water_data.last_energy_tick_ms = current_tick_ms;
        return;
    }

    int64_t delta_ms = current_tick_ms - s_water_data.last_energy_tick_ms;
    if (delta_ms <= 0 || delta_ms > 60000) {
        s_water_data.last_energy_tick_ms = current_tick_ms;
        return;
    }

    float delta_hours = (float)delta_ms / 3600000.0f;
    float energy_delta_kwh = (s_water_data.power / 1000.0f) * delta_hours;

    s_water_data.total_energy_kwh += energy_delta_kwh;
    s_water_data.last_energy_tick_ms = current_tick_ms;
}
