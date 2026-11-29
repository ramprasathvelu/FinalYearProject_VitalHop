#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_random.h"

#define PIN_MISO    GPIO_NUM_19
#define PIN_MOSI    GPIO_NUM_23
#define PIN_SCLK    GPIO_NUM_18
#define PIN_NSS     GPIO_NUM_5
#define PIN_RESET   GPIO_NUM_14
#define PIN_DIO0    GPIO_NUM_26

#define LORA_SPI_HOST SPI2_HOST
#define LORA_HZ       (1000000)
#define LORA_SPI_HZ   LORA_HZ
#define LORA_FREQ_HZ  433920000UL

/* SX1276/SX1278 register addresses */
#define REG_FIFO                 0x00
#define REG_OP_MODE              0x01
#define REG_FRF_MSB              0x06
#define REG_FRF_MID              0x07
#define REG_FRF_LSB              0x08
#define REG_PA_CONFIG            0x09
#define REG_LNA                  0x0C
#define REG_FIFO_ADDR_PTR        0x0D
#define REG_FIFO_TX_BASE_ADDR    0x0E
#define REG_FIFO_RX_BASE_ADDR    0x0F
#define REG_FIFO_RX_CURRENT_ADDR 0x10
#define REG_IRQ_FLAGS            0x12
#define REG_RX_NB_BYTES          0x13
#define REG_MODEM_CONFIG1        0x1D
#define REG_MODEM_CONFIG2        0x1E
#define REG_PREAMBLE_MSB         0x20
#define REG_PREAMBLE_LSB         0x21
#define REG_PAYLOAD_LENGTH       0x22
#define REG_MODEM_CONFIG3        0x26
#define REG_SYNC_WORD            0x39
#define REG_VERSION              0x42
#define REG_PA_DAC               0x4D

#define MODE_LONG_RANGE_MODE 0x88 /* LoRa + low-frequency band */
#define MODE_SLEEP           0x00
#define MODE_STDBY           0x01
#define MODE_TX              0x03
#define MODE_RX_CONTINUOUS   0x05

#define IRQ_RX_DONE  0x40
#define IRQ_TX_DONE  0x08
#define IRQ_CRC_ERR  0x20

static const char *TAG = "VITALHOP_LORA";
static spi_device_handle_t spi;

static esp_err_t sx_write(uint8_t reg, uint8_t value)
{
    uint8_t tx[2] = { (uint8_t)(reg | 0x80), value };
    spi_transaction_t t = {0};
    t.length = 16;
    t.tx_buffer = tx;
    return spi_device_transmit(spi, &t);
}

static esp_err_t sx_read(uint8_t reg, uint8_t *value)
{
    uint8_t tx[2] = { (uint8_t)(reg & 0x7F), 0x00 };
    uint8_t rx[2] = {0};
    spi_transaction_t t = {0};
    t.length = 16;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    esp_err_t err = spi_device_transmit(spi, &t);
    if (err == ESP_OK) *value = rx[1];
    return err;
}

static esp_err_t sx_burst_write(uint8_t reg, const uint8_t *data, size_t len)
{
    if (len > 63) return ESP_ERR_INVALID_SIZE;
    uint8_t tx[64];
    tx[0] = reg | 0x80;
    memcpy(&tx[1], data, len);
    spi_transaction_t t = {0};
    t.length = (len + 1) * 8;
    t.tx_buffer = tx;
    return spi_device_transmit(spi, &t);
}

static esp_err_t sx_burst_read(uint8_t reg, uint8_t *data, size_t len)
{
    if (len > 63) return ESP_ERR_INVALID_SIZE;
    uint8_t tx[64] = {0};
    uint8_t rx[64] = {0};
    tx[0] = reg & 0x7F;
    spi_transaction_t t = {0};
    t.length = (len + 1) * 8;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    esp_err_t err = spi_device_transmit(spi, &t);
    if (err == ESP_OK) memcpy(data, &rx[1], len);
    return err;
}

static void lora_reset(void)
{
    gpio_set_level(PIN_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
}

static esp_err_t lora_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = (1ULL << PIN_NSS) | (1ULL << PIN_RESET),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&out));
    ESP_ERROR_CHECK(gpio_set_level(PIN_NSS, 1));
    ESP_ERROR_CHECK(gpio_set_level(PIN_RESET, 1));

    gpio_config_t in = {
        .pin_bit_mask = (1ULL << PIN_DIO0),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&in));

    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .miso_io_num = PIN_MISO,
        .sclk_io_num = PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LORA_SPI_HOST, &bus, SPI_DMA_DISABLED));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = LORA_SPI_HZ,
        .mode = 0,
        .spics_io_num = PIN_NSS,
        .queue_size = 1
    };
    ESP_ERROR_CHECK(spi_bus_add_device(LORA_SPI_HOST, &dev, &spi));

    lora_reset();

    uint8_t version = 0;
    ESP_ERROR_CHECK(sx_read(REG_VERSION, &version));
    printf("SX127x RegVersion: 0x%02X (SX1276/77/78/79 normally reports 0x12)\n", version);
    if (version != 0x12) {
        ESP_LOGE(TAG, "Unexpected radio version. Check power, SPI wiring and module identity.");
        return ESP_FAIL;
    }

    /* Enter LoRa sleep, then standby before configuring LoRa registers. */
    ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_SLEEP));
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_STDBY));
    vTaskDelay(pdMS_TO_TICKS(20));

    const uint32_t frf = ((uint64_t)LORA_FREQ_HZ << 19) / 32000000U;
    ESP_ERROR_CHECK(sx_write(REG_FRF_MSB, (uint8_t)(frf >> 16)));
    ESP_ERROR_CHECK(sx_write(REG_FRF_MID, (uint8_t)(frf >> 8)));
    ESP_ERROR_CHECK(sx_write(REG_FRF_LSB, (uint8_t)frf));

    /* BW 125 kHz, coding rate 4/5, explicit header. */
    ESP_ERROR_CHECK(sx_write(REG_MODEM_CONFIG1, 0x72));
    /* SF7, CRC enabled. */
    ESP_ERROR_CHECK(sx_write(REG_MODEM_CONFIG2, 0x74));
    /* AGC automatic, low-data-rate optimize disabled for this configuration. */
    ESP_ERROR_CHECK(sx_write(REG_MODEM_CONFIG3, 0x04));

    ESP_ERROR_CHECK(sx_write(REG_PREAMBLE_MSB, 0x00));
    ESP_ERROR_CHECK(sx_write(REG_PREAMBLE_LSB, 0x08));
    ESP_ERROR_CHECK(sx_write(REG_SYNC_WORD, 0x12));
    ESP_ERROR_CHECK(sx_write(REG_FIFO_TX_BASE_ADDR, 0x00));
    ESP_ERROR_CHECK(sx_write(REG_FIFO_RX_BASE_ADDR, 0x00));
    ESP_ERROR_CHECK(sx_write(REG_LNA, 0x23)); /* maximum LNA gain, boost */
    ESP_ERROR_CHECK(sx_write(REG_PA_CONFIG, 0x80)); /* PA_BOOST, nominal +2 dBm */
    ESP_ERROR_CHECK(sx_write(REG_PA_DAC, 0x84)); /* normal PA DAC mode */
    ESP_ERROR_CHECK(sx_write(REG_IRQ_FLAGS, 0xFF)); /* clear pending IRQs */

    printf("LoRa configured: 433.920 MHz, BW 125 kHz, SF7, CR 4/5, CRC ON\n");
    return ESP_OK;
}

#if VITALHOP_ROLE != 0
static esp_err_t lora_send(const uint8_t *payload, uint8_t length)
{
    ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_STDBY));
    ESP_ERROR_CHECK(sx_write(REG_IRQ_FLAGS, 0xFF));
    ESP_ERROR_CHECK(sx_write(REG_FIFO_ADDR_PTR, 0x00));
    ESP_ERROR_CHECK(sx_burst_write(REG_FIFO, payload, length));
    ESP_ERROR_CHECK(sx_write(REG_PAYLOAD_LENGTH, length));
    ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_TX));

    for (int i = 0; i < 300; i++) {
        uint8_t flags = 0;
        esp_err_t err = sx_read(REG_IRQ_FLAGS, &flags);
        if (err != ESP_OK) return err;
        if (flags & IRQ_TX_DONE) {
            ESP_ERROR_CHECK(sx_write(REG_IRQ_FLAGS, IRQ_TX_DONE));
            ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_STDBY));
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_ERROR_CHECK(sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_STDBY));
    return ESP_ERR_TIMEOUT;
}

static esp_err_t lora_start_rx(void)
{
    ESP_ERROR_CHECK(sx_write(REG_IRQ_FLAGS, 0xFF));
    ESP_ERROR_CHECK(sx_write(REG_FIFO_ADDR_PTR, 0x00));
    return sx_write(REG_OP_MODE, MODE_LONG_RANGE_MODE | MODE_RX_CONTINUOUS);
}

static bool lora_read_packet(char *out, size_t out_size)
{
    uint8_t flags = 0;
    if (sx_read(REG_IRQ_FLAGS, &flags) != ESP_OK || !(flags & IRQ_RX_DONE)) return false;
    if (flags & IRQ_CRC_ERR) {
        printf("RX CRC error\n");
        (void)sx_write(REG_IRQ_FLAGS, IRQ_RX_DONE | IRQ_CRC_ERR);
        (void)lora_start_rx();
        return false;
    }
    uint8_t addr = 0, len = 0;
    if (sx_read(REG_FIFO_RX_CURRENT_ADDR, &addr) != ESP_OK ||
        sx_read(REG_RX_NB_BYTES, &len) != ESP_OK || len == 0 || len >= out_size || len > 63) {
        (void)sx_write(REG_IRQ_FLAGS, IRQ_RX_DONE | IRQ_CRC_ERR);
        (void)lora_start_rx();
        return false;
    }
    uint8_t payload[63] = {0};
    (void)sx_write(REG_FIFO_ADDR_PTR, addr);
    if (sx_burst_read(REG_FIFO, payload, len) != ESP_OK) {
        (void)sx_write(REG_IRQ_FLAGS, IRQ_RX_DONE | IRQ_CRC_ERR);
        (void)lora_start_rx();
        return false;
    }
    memcpy(out, payload, len);
    out[len] = '\0';
    (void)sx_write(REG_IRQ_FLAGS, IRQ_RX_DONE | IRQ_CRC_ERR);
    return true;
}


#if VITALHOP_ROLE == 1
static void run_probe_sender(void)
{
    const unsigned long session = esp_random();

    for (unsigned long sequence = 1; ; ++sequence) {
        char probe[48];
        char expected_ack[48];
        const int length = snprintf(probe, sizeof(probe), "VH1|%08lX|%lu", session, sequence);
        snprintf(expected_ack, sizeof(expected_ack), "ACK|%08lX|%lu", session, sequence);
        bool delivered = false;

        for (int attempt = 1; attempt <= 3 && !delivered; ++attempt) {
            ESP_LOGI(TAG, "TX seq=%lu attempt=%d/3", sequence, attempt);
            ESP_ERROR_CHECK(lora_send((const uint8_t *)probe, (uint8_t)length));
            ESP_ERROR_CHECK(lora_start_rx());
            const TickType_t start = xTaskGetTickCount();

            while (xTaskGetTickCount() - start < pdMS_TO_TICKS(1000)) {
                char reply[64];
                if (lora_read_packet(reply, sizeof(reply)) && strcmp(reply, expected_ack) == 0) {
                    ESP_LOGI(TAG, "ACK OK seq=%lu attempt=%d", sequence, attempt);
                    delivered = true;
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(20));
            }

            if (!delivered) {
                ESP_LOGW(TAG, "ACK timeout seq=%lu attempt=%d", sequence, attempt);
            }
        }

        if (!delivered) {
            ESP_LOGW(TAG, "Delivery failed seq=%lu", sequence);
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
#else
static void run_probe_receiver(void)
{
    char previous[64] = "";
    ESP_ERROR_CHECK(lora_start_rx());
    ESP_LOGI(TAG, "Listening for VitalHop probes");

    while (true) {
        char probe[64];
        if (!lora_read_packet(probe, sizeof(probe))) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        unsigned long session = 0;
        unsigned long sequence = 0;
        char extra;
        if (sscanf(probe, "VH1|%8lx|%lu%c", &session, &sequence, &extra) != 2) {
            continue;
        }

        if (strcmp(probe, previous) == 0) {
            ESP_LOGI(TAG, "Duplicate seq=%lu, ACK again", sequence);
        } else {
            strcpy(previous, probe);
            ESP_LOGI(TAG, "New probe session=%08lX seq=%lu", session, sequence);
        }

        char ack[48];
        const int length = snprintf(ack, sizeof(ack), "ACK|%08lX|%lu", session, sequence);

        /* Allow the sender to finish polling TxDone and switch to RX. */
        vTaskDelay(pdMS_TO_TICKS(100));
        ESP_ERROR_CHECK(lora_send((const uint8_t *)ack, (uint8_t)length));
        ESP_ERROR_CHECK(lora_start_rx());
    }
}
#endif
#endif

void app_main(void)
{
    ESP_ERROR_CHECK(lora_init());
#if VITALHOP_ROLE == 0
    ESP_LOGI(TAG, "SPI check passed; radio is in standby");
#elif VITALHOP_ROLE == 1
    run_probe_sender();
#else
    run_probe_receiver();
#endif
}
