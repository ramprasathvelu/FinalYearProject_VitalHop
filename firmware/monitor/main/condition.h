#pragma once
#include <stdint.h>

enum { TEMP = 1, OPTICAL = 2, RHYTHM = 4 };
enum { UNASSESSED, NORMAL, WARNING, EMERGENCY };
enum { WAITING, SCREEN_CLEAR, POSSIBLE_AF, DEMO_CRITICAL };
enum { LIVE_INPUT, REPLAY_COMPARISON, REPLAY_AF, SIMULATED_EMERGENCY };

typedef struct {
  uint32_t temp_at, optical_at, rhythm_at;
  uint16_t pulse, spo2_x10, score_x1000;
  int16_t temp_x100;
  uint8_t valid, af, model, replay;
  uint16_t inference_us, gaps, model_us;
} sensor_state_t;

typedef struct {
  uint8_t status, reason;
} condition_t;

static inline condition_t assess_condition(sensor_state_t reading) {
  /* This predicate is a synthetic demonstration rule. It has no live
     clinical validation and is gated on the synthetic input source. */
  if (reading.replay == SIMULATED_EMERGENCY && (reading.valid & OPTICAL) &&
      reading.pulse < 45 && reading.spo2_x10 < 800)
    return (condition_t){EMERGENCY, DEMO_CRITICAL};
  if ((reading.valid & RHYTHM) && reading.af)
    return (condition_t){WARNING, POSSIBLE_AF};
  if (reading.valid == (TEMP | OPTICAL | RHYTHM))
    return (condition_t){NORMAL, SCREEN_CLEAR};
  return (condition_t){UNASSESSED, WAITING};
}
