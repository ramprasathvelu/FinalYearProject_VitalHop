#pragma once
#include <stdint.h>

enum { TEMP = 1, OPTICAL = 2, RHYTHM = 4 };
enum { UNASSESSED, NORMAL, WARNING, EMERGENCY };
enum {
  WAITING,
  SCREEN_CLEAR,
  POSSIBLE_AF,
  DEMO_CRITICAL,
  LOW_SPO2,
  SLOW_PULSE,
  FAST_PULSE,
  SLOW_ECG,
  FAST_ECG
};
enum {
  LIVE_INPUT,
  REPLAY_COMPARISON,
  REPLAY_AF,
  SIMULATED_EMERGENCY,
  SIM_LOW_SPO2,
  SIM_HIGH_SPO2,
  SIM_SLOW_PULSE,
  SIM_FAST_PULSE,
  SIM_SLOW_ECG,
  SIM_FAST_ECG
};

typedef struct {
  uint32_t temp_at, optical_at, rhythm_at;
  uint16_t pulse, spo2_x10, score_x1000, ecg_bpm;
  int16_t temp_x100;
  uint8_t valid, af, model, replay;
  uint16_t inference_us, gaps, model_us;
} sensor_state_t;

typedef struct {
  uint8_t status, reason;
} condition_t;

static inline condition_t assess_condition(sensor_state_t reading) {
  if ((reading.valid & RHYTHM) && reading.af)
    return (condition_t){WARNING, POSSIBLE_AF};
  if (reading.valid == (TEMP | OPTICAL | RHYTHM))
    return (condition_t){NORMAL, SCREEN_CLEAR};
  return (condition_t){UNASSESSED, WAITING};
}
