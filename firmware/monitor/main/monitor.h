#pragma once
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <stdint.h>
enum { SNAP = 1, EVENT = 2, ACK = 3 };
#include "condition.h"
enum { PERIODIC = 0, FIFO = 1, LATEST = 2 };
typedef struct __attribute__((packed)) {
  uint16_t magic;
  uint8_t version, kind, patient;
  uint32_t session, seq, captured, sent, previous_rtt;
  uint16_t lost, replaced;
  uint8_t condition, reason, source, model, policy, attempt;
} frame_t;
_Static_assert(sizeof(frame_t) <= 63, "radio FIFO capacity");
static inline uint32_t now_ms(void) {
  return (uint32_t)(esp_timer_get_time() / 1000);
}
void start_sensors(void);
sensor_state_t sensor_snapshot(void);
void update_optical(bool valid, int bpm, float spo2);
void start_optical(void);
void start_dashboard(void);
void publish(const frame_t *frame);
int rhythm_features(const int16_t *samples, float *features);
int ecg_rate(const int16_t *samples, int length);

void set_replay(int mode);
