#include "monitor.h"
#if VITALHOP_ROLE == 1
#include "patient_web.h"
#include "simulation.h"
#include <stdatomic.h>
#endif
#include "radio.inc"
#include <fcntl.h>
#include <unistd.h>

#define MAGIC 0x4856
#define CAPACITY 24
static volatile bool muted, drop_one_ack;
static volatile bool inject_temperature_fault, inject_ecg_fault;
#if VITALHOP_ROLE == 1
static portMUX_TYPE queue_lock = portMUX_INITIALIZER_UNLOCKED;
static frame_t queue[CAPACITY], latest;
static int head, count;
static atomic_uint input_source;
bool select_patient_input(unsigned source) {
  if (source > SIM_FAST_ECG)
    return false;
  set_replay(source <= REPLAY_AF ? source : LIVE_INPUT);
  atomic_store(&input_source, source);
  return true;
}
static unsigned policy = LATEST;
static uint32_t session, sequence, last_rtt;
static uint16_t overflow, replaced;
static bool pending;
static frame_t stamp(frame_t f, int kind, uint32_t t) {
  f.magic = MAGIC;
  f.version = 2;
  f.patient = 1;
  f.session = session;
  f.seq = ++sequence;
  f.kind = kind;
  f.policy = policy;
  f.captured = t;
  return f;
}
static void enqueue(frame_t f) {
  if (count == CAPACITY) {
    overflow++;
    return;
  }
  queue[(head + count) % CAPACITY] = f;
  count++;
}
static void collect(void *arg) {
  int previous = -1;
  uint32_t last = now_ms() - 2000;
  for (;;) {
    sensor_state_t reading = sensor_snapshot();
    uint32_t t = now_ms();
    if (t - reading.optical_at > 2500)
      reading.valid &= ~OPTICAL;
    if (t - reading.temp_at > 3000)
      reading.valid &= ~TEMP;
    if (t - reading.rhythm_at > 12000)
      reading.valid &= ~RHYTHM;
    unsigned source = atomic_load(&input_source);
    simulated_vitals_t simulated;
    bool synthetic = simulation_vitals(source, &simulated);
    if (!synthetic && reading.replay != source)
      reading.valid &= ~RHYTHM;
    if (source == REPLAY_AF || source == REPLAY_COMPARISON)
      reading.valid |= TEMP | OPTICAL;
    if (inject_temperature_fault)
      reading.valid &= ~TEMP;
    if (inject_ecg_fault)
      reading.valid &= ~RHYTHM;
    const condition_t assessment =
        synthetic ? simulation_predict(simulated) : assess_condition(reading);
    patient_web_assessment(assessment, source);
    frame_t s = {.condition = assessment.status,
                 .reason = assessment.reason,
                 .source = source,
                 .model = reading.model};
    int status = s.condition | (s.reason << 8) | (s.source << 16);
    bool changed = previous != status;
    portENTER_CRITICAL(&queue_lock);
    if (previous >= 0 && changed && policy != PERIODIC) {
      frame_t e = stamp(s, EVENT, t);
      enqueue(e);
    }
    previous = status;
    if (changed || t - last >= 2000) {
      frame_t f = stamp(s, SNAP, t);
      last = t;
      if (policy == FIFO)
        enqueue(f);
      else {
        if (pending)
          replaced++;
        latest = f;
        pending = true;
      }
    }
    portEXIT_CRITICAL(&queue_lock);
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
#endif
static void commands(void *arg) {
  char line[40];
  size_t used = 0;
  fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
  for (;;) {
    char c;
    while (read(STDIN_FILENO, &c, 1) == 1) {
      if (c == '\r' || c == '\n') {
        line[used] = 0;
        used = 0;
        if (!strcmp(line, "fault-ecg"))
          inject_ecg_fault = true;
        if (!strcmp(line, "restore-ecg"))
          inject_ecg_fault = false;
        if (!strcmp(line, "clock"))
          printf("CLOCK,%lu\n", (unsigned long)now_ms());
        if (!strcmp(line, "offline"))
          muted = true;
        if (!strcmp(line, "online"))
          muted = false;
        if (!strcmp(line, "drop-ack"))
          drop_one_ack = true;
        if (!strcmp(line, "fault-temp"))
          inject_temperature_fault = true;
        if (!strcmp(line, "restore-temp"))
          inject_temperature_fault = false;
#if VITALHOP_ROLE == 1
        if (!strcmp(line, "replay-n") || !strcmp(line, "replay-af") ||
            !strcmp(line, "live")) {
          select_patient_input(!strcmp(line, "replay-n")    ? REPLAY_COMPARISON
                               : !strcmp(line, "replay-af") ? REPLAY_AF
                                                            : LIVE_INPUT);
        }
        if (!strcmp(line, "demo-emergency"))
          select_patient_input(SIMULATED_EMERGENCY);
        const char *modes[] = {"periodic", "fifo", "latest"};
        for (int i = 0; i < 3; i++)
          if (!strcmp(line, modes[i])) {
            portENTER_CRITICAL(&queue_lock);
            policy = i;
            count = head = 0;
            pending = false;
            overflow = replaced = 0;
            portEXIT_CRITICAL(&queue_lock);
          }
#endif
      } else if (used + 1 < sizeof(line))
        line[used++] = c;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
static bool receive_frame(frame_t *f) {
  char data[64];
  if (lora_read_packet(data, sizeof(data)) != sizeof(*f))
    return false;
  memcpy(f, data, sizeof(*f));
  return f->magic == MAGIC && f->version == 2 && f->patient != 0;
}
#if VITALHOP_ROLE == 1
static void sender(void) {
  session = esp_random();
  start_sensors();
  xTaskCreate(collect, "collect", 4096, NULL, 5, NULL);
  start_patient_dashboard();
  bool prefer_event = false;
  for (;;) {
    frame_t f = {0};
    bool from_latest = false;
    portENTER_CRITICAL(&queue_lock);
    if (pending && (!count || !prefer_event)) {
      f = latest;
      from_latest = true;
    } else if (count)
      f = queue[head];
    if (f.kind) {
      f.lost = overflow;
      f.replaced = replaced;
    }
    portEXIT_CRITICAL(&queue_lock);
    if (!f.kind || muted) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    bool ok = false;
    f.previous_rtt = last_rtt;
    for (f.attempt = 1; f.attempt <= (f.policy == PERIODIC ? 1 : 3);
         ++f.attempt) {
      static uint32_t last_tx;
      while (last_tx && now_ms() - last_tx < 1350)
        vTaskDelay(pdMS_TO_TICKS(20));
      if (muted)
        break;
      portENTER_CRITICAL(&queue_lock);
      bool superseded = from_latest && latest.seq != f.seq;
      portEXIT_CRITICAL(&queue_lock);
      if (superseded)
        break;
      f.sent = now_ms();
      last_tx = f.sent;
      printf("SEND,%lu,%lu,%lu,%u,%u,%u\n", (unsigned long)session,
             (unsigned long)f.seq, (unsigned long)f.sent, f.attempt,
             (unsigned)sizeof(f), f.kind);
      if (lora_send((uint8_t *)&f, sizeof(f)) != ESP_OK)
        continue;
      ESP_ERROR_CHECK(lora_start_rx());
      while (now_ms() - f.sent < 900) {
        frame_t ack;
        if (receive_frame(&ack) && ack.kind == ACK && ack.seq == f.seq &&
            ack.session == session && ack.patient == f.patient) {
          last_rtt = now_ms() - f.sent;
          ok = true;
          break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
      }
      printf("TX,%lu,%lu,%u,%u,%lu,%d\n", (unsigned long)session,
             (unsigned long)f.seq, f.policy, f.attempt,
             (unsigned long)(now_ms() - f.sent), ok);
      if (ok)
        break;
    }
    portENTER_CRITICAL(&queue_lock);
    if (ok || f.policy == PERIODIC) {
      if (from_latest) {
        if (latest.seq == f.seq)
          pending = false;
      } else if (count && queue[head].seq == f.seq) {
        head = (head + 1) % CAPACITY;
        count--;
      }
    }
    prefer_event = ok && from_latest;
    portEXIT_CRITICAL(&queue_lock);
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
#endif
void app_main(void) {
  ESP_ERROR_CHECK(lora_init());
  xTaskCreate(commands, "commands", 3072, NULL, 3, NULL);
#if VITALHOP_ROLE == 1
  sender();
#else
  start_dashboard();
  ESP_ERROR_CHECK(lora_start_rx());
  for (;;) {
    frame_t f;
    if (receive_frame(&f) && !muted && (f.kind == EVENT || f.kind == SNAP)) {
      publish(&f);
      if (drop_one_ack) {
        drop_one_ack = false;
        continue;
      }
      printf("ACK_TX,%lu,%lu,%u\n", (unsigned long)f.session,
             (unsigned long)f.seq, (unsigned)sizeof(f));
      f.kind = ACK;
      vTaskDelay(pdMS_TO_TICKS(100));
      ESP_ERROR_CHECK(lora_send((uint8_t *)&f, sizeof(f)));
      ESP_ERROR_CHECK(lora_start_rx());
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
#endif
}
