#include "ambient_light_esp.h"

#include "sdkconfig.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static ambient_light_t s_light;

static void publish(ambient_light_state_t state, uint32_t lux_x10)
{
    portENTER_CRITICAL(&s_mux);
    s_light.state = state;
    s_light.lux_x10 = lux_x10;
    portEXIT_CRITICAL(&s_mux);
}

void ambient_light_get(ambient_light_t *out)
{
    portENTER_CRITICAL(&s_mux);
    *out = s_light;
    portEXIT_CRITICAL(&s_mux);
}

#if CONFIG_GROKY_AMBIENT_LIGHT

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/idf_additions.h"

#define I2C_TIMEOUT_MS 100
#define READ_PERIOD_MS 1000
/* A new gain needs one whole integration. Two covers the one under way. */
#define SETTLE_MS (2 * VEML7700_IT_MS + 50)
#define MAX_FAILS 3

static const char *TAG = "light";

/* Registers are 16 bits, low byte first. */
static esp_err_t write_conf(i2c_master_dev_handle_t dev, int range)
{
    uint16_t conf = ambient_light_conf(range);
    uint8_t buf[3] = {VEML7700_REG_CONF, (uint8_t)(conf & 0xff), (uint8_t)(conf >> 8)};
    return i2c_master_transmit(dev, buf, sizeof(buf), I2C_TIMEOUT_MS);
}

static esp_err_t read_als(i2c_master_dev_handle_t dev, uint16_t *counts)
{
    uint8_t reg = VEML7700_REG_ALS;
    uint8_t buf[2] = {0};
    esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, buf, sizeof(buf), I2C_TIMEOUT_MS);
    *counts = (uint16_t)(buf[0] | (buf[1] << 8));
    return err;
}

static i2c_master_dev_handle_t find_sensor(void)
{
    i2c_master_dev_handle_t dev = NULL;
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = VEML7700_ADDR,
        .scl_speed_hz = 100000,
    };
    if (bsp_i2c_init() != ESP_OK) {
        return NULL;
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == NULL || i2c_master_probe(bus, VEML7700_ADDR, I2C_TIMEOUT_MS) != ESP_OK ||
        i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        return NULL;
    }
    return dev;
}

static void light_task(void *arg)
{
    int range = 0; /* least sensitive first, so bright light cannot saturate it */
    int fails = 0;
    bool configured = false;
    (void)arg;
    i2c_master_dev_handle_t dev = find_sensor();
    if (dev == NULL) {
        ESP_LOGI(TAG, "no VEML7700 fitted");
        publish(AMBIENT_LIGHT_NONE, 0);
        vTaskDeleteWithCaps(NULL);
        return;
    }
    ESP_LOGI(TAG, "VEML7700 found");
    while (true) {
        uint16_t counts = 0;
        esp_err_t err = ESP_OK;
        if (!configured) {
            err = write_conf(dev, range);
            configured = err == ESP_OK;
            vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        }
        if (err == ESP_OK) {
            err = read_als(dev, &counts);
        }
        if (err != ESP_OK) {
            /* It may have lost power, which leaves it shut down: set it up
             * again before the next read. */
            configured = false;
            if (fails < MAX_FAILS && ++fails == MAX_FAILS) {
                ESP_LOGW(TAG, "VEML7700 not answering: %s", esp_err_to_name(err));
                publish(AMBIENT_LIGHT_ERROR, 0);
            }
            vTaskDelay(pdMS_TO_TICKS(READ_PERIOD_MS));
            continue;
        }
        fails = 0;
        int next = ambient_light_next_range(range, counts);
        if (next != range) {
            range = next;
            configured = false;
            continue;
        }
        publish(AMBIENT_LIGHT_OK, ambient_light_lux_x10(range, counts));
        vTaskDelay(pdMS_TO_TICKS(READ_PERIOD_MS));
    }
}

void ambient_light_start(void)
{
    if (xTaskCreatePinnedToCoreWithCaps(light_task, "light", 4096, NULL, 1, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW(TAG, "light task not started");
        publish(AMBIENT_LIGHT_NONE, 0);
    }
}

#else

void ambient_light_start(void)
{
    publish(AMBIENT_LIGHT_NONE, 0);
}

#endif
