#include "water_flow_sensor.h"
#include "yfs201_config.h"
#include "water_data.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/FreeRTOSConfig.h"
#include "freertos/task.h"

static const char *TAG = "YFS201";

static volatile uint32_t s_pulse_count_isr = 0;
static portMUX_TYPE s_pulse_mutex = portMUX_INITIALIZER_UNLOCKED;

static volatile bool s_new_pulse_event = false;
static portMUX_TYPE s_event_mutex = portMUX_INITIALIZER_UNLOCKED;

/* Total pulses received since boot – never reset, used for diagnostics */
static volatile uint32_t s_total_pulses_ever = 0;

static void IRAM_ATTR flow_pulse_isr(void *arg) {
    portENTER_CRITICAL_ISR(&s_pulse_mutex);
    s_pulse_count_isr++;
    s_total_pulses_ever++;
    portEXIT_CRITICAL_ISR(&s_pulse_mutex);

    portENTER_CRITICAL_ISR(&s_event_mutex);
    s_new_pulse_event = true;
    portEXIT_CRITICAL_ISR(&s_event_mutex);
}

static uint32_t get_and_reset_pulse_count(void) {
    uint32_t count;
    portENTER_CRITICAL(&s_pulse_mutex);
    count = s_pulse_count_isr;
    s_pulse_count_isr = 0;
    portEXIT_CRITICAL(&s_pulse_mutex);
    return count;
}

static float calculate_flow_rate(uint32_t pulses, uint32_t period_ms) {
    if (pulses == 0 || period_ms == 0) {
        return 0.0f;
    }
    float flow_rate_lpm = (float)pulses * 60000.0f / (YFS201_PULSES_PER_LITER * (float)period_ms);
    return flow_rate_lpm * 1000.0f; // Convert L/min to mL/min
}

static void update_flow_mode(water_sensor_data_t *data, float flow_rate) {
    static int active_cycles = 0;
    static int idle_cycles = 0;
    static int leak_cycles = 0;
    static int leak_cooldown = 0;

    if (flow_rate >= FLOW_DETECT_THRESHOLD) {
        idle_cycles = 0;
        active_cycles++;

        if (active_cycles >= FLOW_CONFIRM_CYCLES) {
            if (flow_rate < FLOW_LEAK_THRESHOLD) {
                data->mode = FLOW_MODE_LEAK;
                leak_cycles++;
                if (leak_cycles >= LEAK_ALERT_COOLDOWN_CYCLES && leak_cooldown <= 0) {
                    ESP_LOGW(TAG, "PHAT HIEN RO RI! Luu luong: %.0f mL/min", flow_rate);
                    leak_cooldown = LEAK_ALERT_COOLDOWN_CYCLES;
                    leak_cycles = 0;
                }
                if (leak_cooldown > 0) leak_cooldown--;
            } else {
                data->mode = FLOW_MODE_ACTIVE;
                data->flow_detected = true;
                leak_cycles = 0;
                leak_cooldown = 0;
            }
        }
    } else {
        active_cycles = 0;
        idle_cycles++;
        leak_cycles = 0;

        if (idle_cycles >= FLOW_IDLE_CYCLES) {
            data->mode = FLOW_MODE_IDLE;
            data->flow_detected = false;
        }
    }
}

void water_flow_sensor_init(void) {
    ESP_LOGI(TAG, "Khoi tao YF-S201 tren GPIO %d...", YFS201_SIGNAL_PIN);

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << YFS201_SIGNAL_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = YFS201_PULL_UP_ENABLED ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    /* Install ISR service – may already be installed by another component */
    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err == ESP_OK) {
        ESP_LOGI(TAG, "GPIO ISR service installed OK");
    } else if (isr_err == ESP_ERR_INVALID_STATE) {
        ESP_LOGI(TAG, "GPIO ISR service already installed (OK)");
    } else {
        ESP_LOGE(TAG, "gpio_install_isr_service FAILED: %s", esp_err_to_name(isr_err));
        ESP_ERROR_CHECK(isr_err);
    }

    ESP_ERROR_CHECK(gpio_isr_handler_add(YFS201_SIGNAL_PIN, flow_pulse_isr, NULL));

    /* Read and log the current GPIO level for wiring diagnostics */
    int level = gpio_get_level(YFS201_SIGNAL_PIN);
    ESP_LOGI(TAG, "GPIO%d current level: %d (expect HIGH when idle with pull-up)",
             YFS201_SIGNAL_PIN, level);

    ESP_LOGI(TAG, "YF-S201 ready. VCC=5V, Signal=GPIO%d (qua voltage divider 5V->3.3V), GND=GND",
             YFS201_SIGNAL_PIN);
    ESP_LOGI(TAG, "Thong so: %d xung/L, chu ky tinh=%.1fs, nguong=%.0f mL/min",
             (int)YFS201_PULSES_PER_LITER,
             FLOW_CALC_PERIOD_MS / 1000.0f,
             FLOW_DETECT_THRESHOLD);
}

void water_flow_sensor_task(void *pvParameters) {
    ESP_LOGI(TAG, "Water Flow Sensor Task Started...");

    water_flow_sensor_init();

    water_sensor_data_t *data = water_data_get();
    ESP_LOGI(TAG, "YF-S201 sensor bat dau hoat dong.");

    /* ── Startup diagnostic: check for pulses in first 5 seconds ── */
    ESP_LOGI(TAG, "=== DIAGNOSTIC: Monitoring GPIO%d for pulses (5s)... ===", YFS201_SIGNAL_PIN);
    ESP_LOGI(TAG, "  Hay mo van nuoc de kiem tra cam bien hoat dong.");
    for (int i = 0; i < 5; i++) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        uint32_t cur;
        portENTER_CRITICAL(&s_pulse_mutex);
        cur = s_total_pulses_ever;
        portEXIT_CRITICAL(&s_pulse_mutex);

        int level = gpio_get_level(YFS201_SIGNAL_PIN);
        ESP_LOGI(TAG, "  [%d/5s] GPIO level=%d, total_pulses=%lu", i + 1, level, cur);
    }

    uint32_t diag_pulses;
    portENTER_CRITICAL(&s_pulse_mutex);
    diag_pulses = s_total_pulses_ever;
    portEXIT_CRITICAL(&s_pulse_mutex);

    if (diag_pulses == 0) {
        ESP_LOGW(TAG, "=== CANH BAO: Khong nhan duoc xung nao trong 5s! ===");
        ESP_LOGW(TAG, "  Kiem tra:");
        ESP_LOGW(TAG, "  1. Day tin hieu YF-S201 -> GPIO%d (qua voltage divider)", YFS201_SIGNAL_PIN);
        ESP_LOGW(TAG, "  2. Nguon 5V cap cho cam bien");
        ESP_LOGW(TAG, "  3. Van nuoc da mo chua");
        ESP_LOGW(TAG, "  4. Dien tro pull-up ngoai 10kOhm len 3.3V");
    } else {
        ESP_LOGI(TAG, "=== OK: Nhan duoc %lu xung trong 5s. Cam bien hoat dong tot! ===", diag_pulses);
    }

    uint32_t last_calc_time = 0;
    float prev_flow_rate = 0.0f;
    bool first_cycle = true;
    uint32_t debug_cycle_count = 0;

    while (1) {
        uint32_t current_time = xTaskGetTickCount() * portTICK_PERIOD_MS;

        /* Unsigned subtraction handles wrap-around naturally for uint32_t */
        uint32_t elapsed = current_time - last_calc_time;

        if (first_cycle || elapsed >= FLOW_CALC_PERIOD_MS) {
            uint32_t pulses = get_and_reset_pulse_count();
            uint32_t period_ms = first_cycle ? FLOW_CALC_PERIOD_MS : elapsed;

            float flow_rate = calculate_flow_rate(pulses, period_ms);
            float volume_this_cycle = (flow_rate * period_ms) / 60000.0f;

            water_data_lock();
            data->pulse_count += pulses;
            data->total_volume += volume_this_cycle;
            data->flow_rate = flow_rate;
            update_flow_mode(data, flow_rate);
            water_data_unlock();

            /* Always log when flow is detected */
            if (flow_rate != prev_flow_rate || data->mode != FLOW_MODE_IDLE) {
                ESP_LOGI(TAG, "Flow: %.0f mL/min | Total: %.0f mL | Pulses: %lu | Mode: %d",
                         flow_rate, data->total_volume, pulses, data->mode);
                prev_flow_rate = flow_rate;
            }

            /* Periodic raw data log every ~2s to verify sensor input even when idle */
            debug_cycle_count++;
            if (debug_cycle_count >= (2000 / FLOW_CALC_PERIOD_MS)) {
                uint32_t total;
                portENTER_CRITICAL(&s_pulse_mutex);
                total = s_total_pulses_ever;
                portEXIT_CRITICAL(&s_pulse_mutex);

                int level = gpio_get_level(YFS201_SIGNAL_PIN);
                ESP_LOGI(TAG, "[RAW DATA] GPIO%d level=%d | cycle_pulses=%lu | total_ever=%lu | flow=%.0f mL/min",
                         YFS201_SIGNAL_PIN, level, pulses, total, flow_rate);
                debug_cycle_count = 0;
            }

            last_calc_time = current_time;
            first_cycle = false;
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
