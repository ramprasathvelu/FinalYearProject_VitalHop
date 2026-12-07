#include "esp_http_server.h"
#include "monitor.h"
#include "simulation.h"
#include "web_ap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define HISTORY 48
typedef struct {
  frame_t f;
  uint32_t arrived;
} entry_t;
typedef struct {
  uint8_t id;
  const char *name, *address, *reference;
  entry_t live;
  uint32_t last_seen, session;
  bool seen, have_live;
} patient_t;
/* Provision identity at the PHC. Keep names and addresses off the radio. */
static patient_t roster[] = {
    {.id = 1,
     .name = "Demo Patient",
     .address = "12 Sample Street",
     .reference = "PHC-001"},
};
static entry_t entries[HISTORY];
static uint32_t total, duplicates;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
void publish(const frame_t *f) {
  uint32_t t = now_ms();
  bool duplicate = false;
  patient_t *patient = NULL;
  for (size_t i = 0; i < sizeof(roster) / sizeof(roster[0]); ++i)
    if (roster[i].id == f->patient)
      patient = &roster[i];
  if (!patient)
    return;
  portENTER_CRITICAL(&lock);
  patient->last_seen = t;
  patient->seen = true;
  if (patient->session != f->session) {
    patient->session = f->session;
    patient->have_live = false;
  }
  for (int i = 0; i < HISTORY; i++)
    if (entries[i].f.kind && entries[i].f.patient == f->patient &&
        entries[i].f.session == f->session && entries[i].f.seq == f->seq) {
      duplicate = true;
      break;
    }
  if (duplicate)
    duplicates++;
  else {
    entry_t e = {*f, t};
    entries[total++ % HISTORY] = e;
    if (f->kind == SNAP &&
        (!patient->have_live || (int32_t)(f->seq - patient->live.f.seq) > 0)) {
      patient->live = e;
      patient->have_live = true;
    }
  }
  portEXIT_CRITICAL(&lock);
  printf("RX,%lu,%lu,%lu,%u,%lu,%lu,%lu,%u,%d,%u,%u\n", (unsigned long)t,
         (unsigned long)f->session, (unsigned long)f->seq, f->kind,
         (unsigned long)f->captured, (unsigned long)f->sent,
         (unsigned long)f->previous_rtt, f->attempt, duplicate, f->condition,
         f->source);
}
extern const char html[] asm("_binary_index_html_start");
static esp_err_t page(httpd_req_t *r) {
  httpd_resp_set_type(r, "text/html");
  return httpd_resp_sendstr(r, html);
}
static esp_err_t state(httpd_req_t *r) {
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  if (httpd_resp_sendstr_chunk(r, "[") != ESP_OK)
    return ESP_FAIL;
  for (size_t i = 0; i < sizeof(roster) / sizeof(roster[0]); ++i) {
    portENTER_CRITICAL(&lock);
    patient_t patient = roster[i];
    uint32_t dup = duplicates;
    portEXIT_CRITICAL(&lock);
    frame_t f = patient.live.f;
    uint32_t t = now_ms();
    char out[640];
    /* The compiled roster above uses plain names without JSON control
     * characters. */
    snprintf(
        out, sizeof(out),
        "%s{\"id\":%u,\"name\":\"%s\",\"address\":\"%s\",\"reference\":\"%s\","
        "\"seen\":%s,\"live\":%s,\"link_age\":%lu,\"age\":%lu,"
        "\"condition\":%u,\"reason\":%u,\"source\":%u,\"model\":%u,\"summary\":"
        "\"%s\","
        "\"mode\":%u,\"rtt\":%lu,\"duplicates\":%lu,\"lost\":%u}",
        i ? "," : "", patient.id, patient.name, patient.address,
        patient.reference, patient.seen ? "true" : "false",
        patient.have_live ? "true" : "false",
        (unsigned long)(t - patient.last_seen),
        (unsigned long)(t - patient.live.arrived + f.sent - f.captured),
        f.condition, f.reason, f.source, f.model,
        assessment_summary(f.condition, f.reason, f.source), f.policy,
        (unsigned long)f.previous_rtt, (unsigned long)dup, f.lost);
    if (httpd_resp_sendstr_chunk(r, out) != ESP_OK)
      return ESP_FAIL;
  }
  if (httpd_resp_sendstr_chunk(r, "]") != ESP_OK)
    return ESP_FAIL;
  return httpd_resp_sendstr_chunk(r, NULL);
}
static esp_err_t csv(httpd_req_t *r) {
  entry_t *copy = malloc(sizeof(entries));
  if (!copy)
    return httpd_resp_send_500(r);
  portENTER_CRITICAL(&lock);
  memcpy(copy, entries, sizeof(entries));
  uint32_t n = total;
  portEXIT_CRITICAL(&lock);
  httpd_resp_set_type(r, "text/csv");
  httpd_resp_sendstr_chunk(
      r, "session,sequence,kind,source_ms,send_ms,receiver_ms,condition,"
         "reason,policy,attempt,prior_rtt_ms,overflow,superseded,patient_id,"
         "source\n");
  for (uint32_t i = n > HISTORY ? n - HISTORY : 0; i < n; i++) {
    entry_t e = copy[i % HISTORY];
    frame_t f = e.f;
    char row[200];
    snprintf(row, sizeof(row),
             "%lu,%lu,%u,%lu,%lu,%lu,%u,%u,%u,%u,%lu,%u,%u,%u,%u\n",
             (unsigned long)f.session, (unsigned long)f.seq, f.kind,
             (unsigned long)f.captured, (unsigned long)f.sent,
             (unsigned long)e.arrived, f.condition, f.reason, f.policy,
             f.attempt, (unsigned long)f.previous_rtt, f.lost, f.replaced,
             f.patient, f.source);
    if (httpd_resp_sendstr_chunk(r, row) != ESP_OK) {
      free(copy);
      return ESP_FAIL;
    }
  }
  free(copy);
  return httpd_resp_sendstr_chunk(r, NULL);
}
void start_dashboard(void) {
  ESP_ERROR_CHECK(start_web_ap("VitalHop-PHC"));
  httpd_handle_t server;
  httpd_config_t h = HTTPD_DEFAULT_CONFIG();
  ESP_ERROR_CHECK(httpd_start(&server, &h));
  httpd_uri_t routes[] = {
      {.uri = "/", .method = HTTP_GET, .handler = page},
      {.uri = "/state", .method = HTTP_GET, .handler = state},
      {.uri = "/history.csv", .method = HTTP_GET, .handler = csv}};
  for (int i = 0; i < 3; i++)
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &routes[i]));
}
