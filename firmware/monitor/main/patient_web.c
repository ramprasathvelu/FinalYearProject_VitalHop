#include "monitor.h"
#include "patient_web.h"
#include "web_ap.h"
#include "simulation.h"
#include <math.h>
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ECG_COUNT 384
#define OPTICAL_COUNT 300
#define TEMP_COUNT 60
#define NO_TEMPERATURE INT32_MIN

typedef struct {
  int32_t *values;
  size_t capacity, count, next;
} trace_t;

static int32_t ecg_values[ECG_COUNT], red_values[OPTICAL_COUNT];
static int32_t ir_values[OPTICAL_COUNT], temp_values[TEMP_COUNT];
static trace_t ecg = {.values = ecg_values, .capacity = ECG_COUNT};
static trace_t red = {.values = red_values, .capacity = OPTICAL_COUNT};
static trace_t ir = {.values = ir_values, .capacity = OPTICAL_COUNT};
static trace_t temperature = {.values = temp_values, .capacity = TEMP_COUNT};
static portMUX_TYPE web_lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned ecg_source, assessment_source;
static uint32_t last_ecg, last_optical;
static condition_t condition;

static void append(trace_t *trace, int32_t value) {
  trace->values[trace->next] = value;
  trace->next = (trace->next + 1) % trace->capacity;
  if (trace->count < trace->capacity)
    ++trace->count;
}

void patient_web_assessment(condition_t assessment, unsigned source) {
  portENTER_CRITICAL(&web_lock);
  condition = assessment;
  assessment_source = source;
  portEXIT_CRITICAL(&web_lock);
}

void patient_web_ecg(int sample, unsigned source, bool valid) {
  uint32_t t = now_ms();
  portENTER_CRITICAL(&web_lock);
  if (source != ecg_source || !valid)
    ecg.next = ecg.count = 0;
  ecg_source = source;
  if (valid) {
    append(&ecg, sample);
    last_ecg = t;
  }
  portEXIT_CRITICAL(&web_lock);
}

void patient_web_optical(uint32_t r, uint32_t i, bool valid) {
  uint32_t t = now_ms();
  portENTER_CRITICAL(&web_lock);
  if (valid) {
    append(&red, r);
    append(&ir, i);
    last_optical = t;
  } else {
    red.next = red.count = ir.next = ir.count = 0;
  }
  portEXIT_CRITICAL(&web_lock);
}

void patient_web_temperature(int centi_c, bool valid) {
  portENTER_CRITICAL(&web_lock);
  append(&temperature, valid ? centi_c : NO_TEMPERATURE);
  portEXIT_CRITICAL(&web_lock);
}

typedef struct {
  int32_t ecg[ECG_COUNT], red[OPTICAL_COUNT], ir[OPTICAL_COUNT], temp[TEMP_COUNT];
  size_t ecg_count, optical_count, temp_count;
  unsigned waveform_source, condition_source;
  condition_t assessment;
} web_snapshot_t;

static size_t copy_trace(const trace_t *trace, int32_t *destination) {
  size_t first = (trace->next + trace->capacity - trace->count) % trace->capacity;
  size_t tail = trace->capacity - first;
  if (tail > trace->count)
    tail = trace->count;
  memcpy(destination, trace->values + first, tail * sizeof(int32_t));
  memcpy(destination + tail, trace->values, (trace->count - tail) * sizeof(int32_t));
  return trace->count;
}

static esp_err_t send_trace(httpd_req_t *req, const char *key,
                            const int32_t *values, size_t count) {
  char batch[256];
  size_t used = snprintf(batch, sizeof(batch), ",\"%s\":[", key);
  for (size_t n = 0; n < count; ++n) {
    if (sizeof(batch) - used < 16) {
      esp_err_t err = httpd_resp_send_chunk(req, batch, used);
      if (err != ESP_OK)
        return err;
      used = 0;
    }
    const char *separator = n ? "," : "";
    if (values[n] == NO_TEMPERATURE)
      used += snprintf(batch + used, sizeof(batch) - used, "%snull", separator);
    else
      used += snprintf(batch + used, sizeof(batch) - used, "%s%ld", separator,
                       (long)values[n]);
  }
  batch[used++] = ']';
  return httpd_resp_send_chunk(req, batch, used);
}

extern const char patient_html[] asm("_binary_patient_html_start");

static esp_err_t page(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  return httpd_resp_sendstr(req, patient_html);
}

static float peak(float phase, float position, float width) {
  float distance = (phase - position) / width;
  return expf(-distance * distance);
}

static void fill_simulation(web_snapshot_t *s, simulated_vitals_t v, uint32_t t) {
  float elapsed = (t % 60000) / 1000.f;
  for (size_t n = 0; n < ECG_COUNT; ++n) {
    float phase = fmodf((elapsed + n / 128.f) * v.ecg_bpm / 60.f, 1.f);
    float lead = 70 * peak(phase, .18, .04) - 100 * peak(phase, .34, .018) +
                770 * peak(phase, .37, .018) - 160 * peak(phase, .40, .022) +
                170 * peak(phase, .64, .08);
    s->ecg[n] = 1850 + (int)lead;
  }
  for (size_t n = 0; n < OPTICAL_COUNT; ++n) {
    float phase = (elapsed + n / 100.f) * v.pulse * 6.2831853f / 60.f;
    float pulse = sinf(phase) + .22f * sinf(2 * phase - .7f);
    float red_amplitude = 150 + (1000 - v.spo2_x10) * 2;
    s->red[n] = 21600 + (int)(red_amplitude * pulse);
    s->ir[n] = 22900 + (int)(420 * pulse);
  }
  for (size_t n = 0; n < TEMP_COUNT; ++n)
    s->temp[n] = v.temp_x100;
  s->ecg_count = ECG_COUNT;
  s->optical_count = OPTICAL_COUNT;
  s->temp_count = TEMP_COUNT;
  s->waveform_source = s->condition_source;
}

static esp_err_t change_input(httpd_req_t *req) {
  char control[4];
  if (httpd_req_get_hdr_value_str(req, "X-VitalHop-Input", control,
                                sizeof(control)) != ESP_OK ||
      strcmp(control, "1") != 0)
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Use the patient input selector");
  char value[4] = {0};
  if (req->content_len < 1 || req->content_len >= sizeof(value))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid input selection");
  size_t received = 0;
  while (received < req->content_len) {
    int n = httpd_req_recv(req, value + received, req->content_len - received);
    if (n <= 0)
      return ESP_FAIL;
    received += n;
  }
  unsigned source = 0;
  for (size_t i = 0; i < received; ++i) {
    if (value[i] < '0' || value[i] > '9')
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid input selection");
    source = 10 * source + value[i] - '0';
  }
  if (!select_patient_input(source))
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown input");
  return httpd_resp_sendstr(req, "OK");
}

static esp_err_t state(httpd_req_t *req) {
  web_snapshot_t *s = malloc(sizeof(*s));
  if (!s)
    return httpd_resp_send_500(req);

  sensor_state_t reading = sensor_snapshot();
  uint32_t t = now_ms();
  portENTER_CRITICAL(&web_lock);
  s->ecg_count = (int32_t)(t - last_ecg) < 500 ? copy_trace(&ecg, s->ecg) : 0;
  s->optical_count = (int32_t)(t - last_optical) < 500 ? copy_trace(&ir, s->ir) : 0;
  if (s->optical_count)
    copy_trace(&red, s->red);
  s->temp_count = copy_trace(&temperature, s->temp);
  s->waveform_source = ecg_source;
  s->condition_source = assessment_source;
  s->assessment = condition;
  portEXIT_CRITICAL(&web_lock);

  bool optical_valid = (reading.valid & OPTICAL) && s->optical_count &&
                       t - reading.optical_at <= 2500;
  bool temp_valid = (reading.valid & TEMP) && t - reading.temp_at <= 3000;
  bool rhythm_valid = (reading.valid & RHYTHM) && s->ecg_count &&
                      reading.replay == s->waveform_source &&
                      t - reading.rhythm_at <= 12000;
  if (!temp_valid && s->temp_count)
    s->temp[s->temp_count - 1] = NO_TEMPERATURE;
  simulated_vitals_t simulated;
  bool synthetic = simulation_vitals(s->condition_source, &simulated);
  if (synthetic) {
    fill_simulation(s, simulated, t);
    optical_valid = temp_valid = true;
    reading.pulse = simulated.pulse;
    reading.spo2_x10 = simulated.spo2_x10;
    reading.temp_x100 = simulated.temp_x100;
    reading.ecg_bpm = simulated.ecg_bpm;
    rhythm_valid = false;
  }
  char header[720];
  snprintf(header, sizeof(header),
           "{\"condition\":%u,\"reason\":%u,\"source\":%u,\"ecg_source\":%u,"
           "\"optical_valid\":%s,\"temperature_valid\":%s,\"rhythm_valid\":%s,"
           "\"pulse\":%u,\"spo2_x10\":%u,\"temp_x100\":%d,\"rhythm_score\":%u,"
           "\"ecg_bpm\":%u,\"synthetic\":%s,\"af\":%s,\"summary\":\"%s\",\"uptime_ms\":%lu}",
           s->assessment.status, s->assessment.reason, s->condition_source,
           s->waveform_source, optical_valid ? "true" : "false",
           temp_valid ? "true" : "false", rhythm_valid ? "true" : "false",
           optical_valid ? reading.pulse : 0, optical_valid ? reading.spo2_x10 : 0,
           temp_valid ? reading.temp_x100 : 0,
           rhythm_valid ? reading.score_x1000 : 0,
           synthetic || (s->ecg_count && reading.replay == s->waveform_source)
             ? reading.ecg_bpm : 0,
           synthetic ? "true" : "false", rhythm_valid && reading.af ? "true" : "false",
           assessment_summary(s->assessment.status, s->assessment.reason, s->condition_source),
           (unsigned long)t);
  /* Add the arrays before closing the object. */
  header[strlen(header) - 1] = '\0';
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t err = httpd_resp_sendstr_chunk(req, header);
  if (err == ESP_OK) err = send_trace(req, "ecg", s->ecg, s->ecg_count);
  if (err == ESP_OK) err = send_trace(req, "red", s->red, s->optical_count);
  if (err == ESP_OK) err = send_trace(req, "ir", s->ir, s->optical_count);
  if (err == ESP_OK) err = send_trace(req, "temperature", s->temp, s->temp_count);
  free(s);
  if (err == ESP_OK) err = httpd_resp_sendstr_chunk(req, "}");
  if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
  return err;
}

void start_patient_dashboard(void) {
  esp_err_t err = start_web_ap("VitalHop-Patient");
  httpd_handle_t server = NULL;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.lru_purge_enable = true;
  if (err == ESP_OK) err = httpd_start(&server, &cfg);
  const httpd_uri_t home = {.uri = "/", .method = HTTP_GET, .handler = page};
  const httpd_uri_t api = {.uri = "/vitals", .method = HTTP_GET, .handler = state};
  const httpd_uri_t scenario = {.uri = "/scenario", .method = HTTP_POST, .handler = change_input};
  if (err == ESP_OK) err = httpd_register_uri_handler(server, &home);
  if (err == ESP_OK) err = httpd_register_uri_handler(server, &api);
  if (err == ESP_OK) err = httpd_register_uri_handler(server, &scenario);
  if (err != ESP_OK)
    ESP_LOGE("patient_web", "Dashboard unavailable: %s", esp_err_to_name(err));
}
