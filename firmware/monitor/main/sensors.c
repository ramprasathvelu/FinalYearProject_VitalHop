#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "monitor.h"
#include "patient_web.h"
#include "predict.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static sensor_state_t state;
sensor_state_t sensor_snapshot(void) {
  portENTER_CRITICAL(&lock);
  sensor_state_t copy = state;
  portEXIT_CRITICAL(&lock);
  return copy;
}
void update_optical(bool valid, int bpm, float spo2) {
  uint32_t t = now_ms();
  portENTER_CRITICAL(&lock);
  state.optical_at = t;
  state.valid &= ~OPTICAL;
  if (valid) {
    state.valid |= OPTICAL;
    state.pulse = bpm;
    state.spo2_x10 = lroundf(10 * spo2);
  }
  portEXIT_CRITICAL(&lock);
}
/* Externally powered, single-drop DS18B20. Open drain releases the pull-up. */
static bool reset_wire(void) {
  gpio_set_level(4, 0);
  esp_rom_delay_us(480);
  gpio_set_level(4, 1);
  esp_rom_delay_us(70);
  bool present = !gpio_get_level(4);
  esp_rom_delay_us(410);
  return present;
}
static int slot(int bit) {
  gpio_set_level(4, 0);
  esp_rom_delay_us(bit ? 3 : 60);
  gpio_set_level(4, 1);
  esp_rom_delay_us(bit ? 10 : 2);
  int value = gpio_get_level(4);
  esp_rom_delay_us(bit ? 52 : 5);
  return value;
}
static void wire_byte(unsigned b) {
  for (int i = 0; i < 8; i++)
    slot((b >> i) & 1);
}
static void temperature(void *arg) {
  gpio_set_direction(4, GPIO_MODE_INPUT_OUTPUT_OD);
  gpio_set_level(4, 1);
  for (;;) {
    bool ok = reset_wire();
    if (ok) {
      wire_byte(0xcc);
      wire_byte(0x44);
    }
    vTaskDelay(pdMS_TO_TICKS(800));
    ok = ok && reset_wire();
    uint8_t bytes[9] = {0}, crc = 0;
    if (ok) {
      wire_byte(0xcc);
      wire_byte(0xbe);
      for (int j = 0; j < 9; j++)
        for (int i = 0; i < 8; i++)
          bytes[j] |= slot(1) << i;
      for (int j = 0; j < 9; j++) {
        crc ^= bytes[j];
        for (int i = 0; i < 8; i++)
          crc = (crc >> 1) ^ ((crc & 1) ? 0x8c : 0);
      }
      ok = crc == 0 && bytes[7] == 0x10;
    }
    int16_t raw = (int16_t)(bytes[0] | (bytes[1] << 8));
    uint32_t t = now_ms();
    portENTER_CRITICAL(&lock);
    state.temp_at = t;
    state.valid &= ~TEMP;
    bool valid = ok && raw >= -880 && raw <= 2000;
    if (valid) {
      state.valid |= TEMP;
      state.temp_x100 = raw * 100 / 16;
    }
    portEXIT_CRITICAL(&lock);
    patient_web_temperature(raw * 100 / 16, valid);
    vTaskDelay(pdMS_TO_TICKS(150));
  }
}
static TaskHandle_t ecg_task;
static void tick(void *arg) { xTaskNotifyGive(ecg_task); }
static int16_t ring[3840], window[3840];
enum { RATE_SAMPLES = 512, RATE_HOP = 256, RHYTHM_HOP = 640 };
static volatile int replay_choice;
static volatile unsigned generation;
static unsigned job_generation;
static int job_mode;
static int job_samples;
static volatile bool job_busy;
static TaskHandle_t worker;
#ifdef AF_MODEL_VERSION
#include "af_replay.h"
#endif
void set_replay(int mode) { replay_choice = mode; }
static void infer_task(void *arg) {
  for (;;) {
    job_busy = false;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#ifdef AF_MODEL_VERSION
    float f[6], score = 0;
    int64_t start = esp_timer_get_time();
    bool full = job_samples == 3840;
    bool valid = full && rhythm_features(window, f);
    int rate = ecg_rate(window + job_samples - RATE_SAMPLES, RATE_SAMPLES);
    int64_t model_start = esp_timer_get_time();
    if (valid) {
      score = af_predict(f);
    }
    uint16_t model_time = esp_timer_get_time() - model_start;
    uint32_t t = now_ms();
    uint16_t elapsed = esp_timer_get_time() - start;
    portENTER_CRITICAL(&lock);
    if (generation != job_generation || replay_choice != job_mode) {
      portEXIT_CRITICAL(&lock);
      continue;
    }
    state.ecg_bpm = rate;
    if (full) {
      state.valid &= ~RHYTHM;
      if (valid)
        state.valid |= RHYTHM;
      state.rhythm_at = t;
      state.score_x1000 = lroundf(score * 1000);
      state.af = valid && score >= cutoff[0];
      state.model = AF_MODEL_VERSION;
      state.inference_us = elapsed;
      state.model_us = model_time;
    }
    portEXIT_CRITICAL(&lock);
    if (job_mode && valid)
      printf("MODEL,%d,%.6f,%u,%u,%lu\n", job_mode, (double)score, elapsed,
             model_time, (unsigned long)uxTaskGetStackHighWaterMark(NULL));
#endif
  }
}
static void ecg(void *arg) {
  adc_oneshot_unit_handle_t adc;
  adc_oneshot_unit_init_cfg_t cfg = {.unit_id = ADC_UNIT_1};
  ESP_ERROR_CHECK(adc_oneshot_new_unit(&cfg, &adc));
  adc_oneshot_chan_cfg_t ch = {.bitwidth = ADC_BITWIDTH_12,
                               .atten = ADC_ATTEN_DB_12};
  ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, ADC_CHANNEL_6, &ch));
  gpio_set_direction(32, GPIO_MODE_INPUT);
  gpio_set_direction(33, GPIO_MODE_INPUT);
  ecg_task = xTaskGetCurrentTaskHandle();
  esp_timer_handle_t timer;
  esp_timer_create_args_t args = {.callback = tick, .name = "ecg"};
  ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
  ESP_ERROR_CHECK(esp_timer_start_periodic(timer, 3906));
  int count = 0, pos = 0, first = -1, mode = -1, replay_index = 0;
  int rate_hop = 0;
  for (;;) {
    uint32_t ticks = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int sample = 0;
    if (mode != replay_choice) {
      mode = replay_choice;
      count = 0;
      rate_hop = 0;
      pos = 0;
      first = -1;
      replay_index = 0;
      generation++;
      portENTER_CRITICAL(&lock);
      state.valid &= ~RHYTHM;
      state.ecg_bpm = 0;
      state.replay = mode;
      portEXIT_CRITICAL(&lock);
      patient_web_ecg(0, mode, false);
    }
    if (!mode && (ticks != 1 || gpio_get_level(32) || gpio_get_level(33) ||
                   adc_oneshot_read(adc, ADC_CHANNEL_6, &sample) != ESP_OK ||
                   sample < 3 || sample > 4092)) {
      generation++;
      count = 0;
      rate_hop = 0;
      first = -1;
      uint32_t t = now_ms();
      portENTER_CRITICAL(&lock);
      state.valid &= ~RHYTHM;
      state.ecg_bpm = 0;
      state.rhythm_at = t;
      state.gaps += ticks - 1;
      portEXIT_CRITICAL(&lock);
      patient_web_ecg(0, mode, false);
      continue;
    }
    if (first < 0) {
      first = sample;
      continue;
    }
#ifdef AF_MODEL_VERSION
    if (mode) {
      sample = first = (mode == 1 ? replay_0 : replay_1)[replay_index];
      replay_index = (replay_index + 1) % 3840;
    }
#endif
    ring[pos] = (sample + first) / 2;
    patient_web_ecg(ring[pos], mode, true);
    first = -1;
    pos = (pos + 1) % 3840;
    count++;
    rate_hop++;
    bool full = count >= 3840;
    if (job_busy || (!full && (count < RATE_SAMPLES || rate_hop < RATE_HOP)))
      continue;
    job_samples = full ? 3840 : RATE_SAMPLES;
    int start = (pos + 3840 - job_samples) % 3840;
    int span = 3840 - start;
    if (span > job_samples)
      span = job_samples;
    memcpy(window, ring + start, span * sizeof(*ring));
    memcpy(window + span, ring, (job_samples - span) * sizeof(*ring));
    if (full)
      count -= RHYTHM_HOP;
    rate_hop = 0;
    job_busy = true;
    job_generation = generation;
    job_mode = mode;
    xTaskNotifyGive(worker);
  }
}
void start_sensors(void) {
  xTaskCreate(temperature, "temperature", 3072, NULL, 4, NULL);
  xTaskCreate(infer_task, "inference", 32768, NULL, 4, &worker);
  xTaskCreate(ecg, "ecg", 4096, NULL, 10, NULL);
  start_optical();
}
