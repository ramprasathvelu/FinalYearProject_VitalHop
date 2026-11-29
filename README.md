# VitalHop

Freshness-aware offline vital-sign monitoring over two-node LoRa.

## Problem Statement

The PHC needs to see which enrolled patients require attention over an offline
LoRa link. Sensor streams require constant interpretation and can make old
information look current during an outage. VitalHop processes sensor inputs at
the patient node and reports a compact condition update with its source and age.

**Research question:** After a LoRa outage, does sending the latest patient
condition first restore a fresh PHC view faster than oldest-first replay while
still delivering retained condition changes?

## Objectives

- Acquire pulse rate, SpO2, contact temperature and single-lead ECG locally.
- Run the ECG TinyML screen on the patient node and apply the local condition rule.
- Give PHC staff an urgency-ordered list by patient identity and current condition.
- Show lost contact and preserve recent condition changes for later review.
- Compare recovery time, event delivery and airtime across three link policies.

## Proposed Solution

One ESP32 acquires the vital signals, runs the ECG model and determines the
condition. The second ESP32 acknowledges LoRa packets and serves the patient list
over its local Wi-Fi access point. The receiver matches each transmitted ID to
its local identity record.

## Methodology

1. **Acquire and assess.** Track input availability on Node 1, classify a 30-second ECG window, and apply the condition rule.
2. **Send and acknowledge.** Send the ID, condition, reason, source and technical delivery metadata. Retry and deduplicate by sender session and sequence.
3. **Recover.** Keep the newest report in a replaceable slot and condition changes in a bounded queue. On recovery, prioritize a fresh report and replay retained changes to the history.
4. **Display and evaluate.** Review the urgency-ordered patient list. Compare periodic delivery, FIFO and latest-first recovery using the same scripted outages. Report time to a fresh condition, event delivery, duplicates and airtime.

## Block Diagram

```text
 Pulse / SpO₂ sensor    Temperature sensor    ECG module
          │                     │                    │
          └─────────────────────┼────────────────────┘
                                ▼
               NODE 1 — Patient sensor node
             ESP32: acquire, assess, and buffer
                         SX1278 + antenna
                                ⇅
                  Patient ID, condition, and ACKs
                                ⇅
                         SX1278 + antenna
               NODE 2 — Monitoring station
             ESP32: receive, deduplicate, track age
                                │
                     Local Wi-Fi access point
                                ▼
           Phone/laptop dashboard: patient list and condition history
```

## Connections

The pin tables assume ESP32 DevKit V1 / ESP32-WROOM-32, SX1278 RA-02, MAX30102, DS18B20, and AD8232 modules, as listed in the project handover. Confirm the actual board labels and breakout supply requirements before wiring. The LoRa pins match the existing test firmware. The temperature and ECG pins are proposed assignments.

### LoRa wiring on both nodes

| SX1278 RA-02 pin | ESP32 connection |
| --- | --- |
| VCC | 3.3 V |
| GND | GND |
| SCK | GPIO 18 |
| MISO | GPIO 19 |
| MOSI | GPIO 23 |
| NSS / CS | GPIO 5 |
| RESET | GPIO 14 |
| DIO0 | GPIO 26 |
| ANT | Matching antenna on each module |

Connect each antenna before transmitting. Use a stable 3.3 V supply for the radio, and verify the configured channel, radiated power, and duty cycle against local rules before on-air tests.

### Sensor wiring on Node 1 only

| Module | Signal connections | Power and notes |
| --- | --- | --- |
| MAX30102 pulse and SpO₂ | SDA → GPIO 21, SCL → GPIO 22 | Connect GND and use the supply voltage specified for the actual breakout. Verify that its I²C levels are ESP32-compatible. |
| DS18B20 temperature | DQ → GPIO 4 | VDD → 3.3 V, GND → GND. Add a 4.7 kΩ resistor between DQ and 3.3 V unless the module already has a pull-up. |
| AD8232 ECG | OUT → GPIO 34 (ADC1), LO+ → GPIO 32, LO− → GPIO 33 | For the expected 3.3 V breakout, connect 3.3 V and GND. Verify breakout markings and the ADC signal range. Use a simulator or recorded data for bench evaluation. |

Use a common ground for the ESP32 and connected modules **within each node**. Node 2 needs its own power and radio connections. The nodes communicate wirelessly.

## Components Required

| Component | Quantity | Availability and use |
| --- | ---: | --- |
| ESP32 boards | 2 | Available. One sender and one receiver. |
| LoRa modules | 2 | Available. One per ESP32. |
| Matching LoRa antennas | 2 | Available. One per radio. |
| Pulse and SpO₂ sensor | 1 | Available. Confirm the breakout model. |
| Temperature sensor | 1 | Available. Confirm the sensor model. |
| ECG module | 1 | Available. Wiring and bench verification pending. |
| Jumper wires | As needed | Available. |
| 4.7 kΩ resistor | 1 if required | Check whether the temperature module already includes a pull-up. |
| USB cables and power sources | 2 sets | Use existing cables and supplies for programming and bench power. |
| Phone or laptop | 1 | Use an existing device to view the dashboard. |

## Condition-first monitoring

Node 1 processes all three sensors locally. The ECG TinyML model screens a
30-second window for possible atrial fibrillation (AF). A local decision rule
combines that result with input availability. LoRa sends the patient ID,
condition, assessment reason and source, plus the fields needed for delivery,
ordering and timing. Pulse, SpO2, temperature, waveforms and model scores stay
on Node 1.

Node 2 resolves the ID against its local PHC roster and shows a list ordered by
urgency. The prototype has one enrolled patient with a fictional name, address
and PHC reference. To enroll additional patients, add unique ID records to the
PHC firmware roster and assign the matching ID in each sender build. Keep names
and addresses on the PHC station.

| Condition | Meaning in this prototype |
| --- | --- |
| Normal | The required inputs are usable and the ECG screen did not flag possible AF. |
| Warning | The ECG TinyML screen flagged possible AF. |
| Emergency | An explicitly enabled synthetic critical-input scenario triggered the local demo rule. |
| Awaiting assessment | The sender has insufficient usable data for a Normal result. |
| Status unavailable | The PHC has no fresh condition report. The previous report is identified as historical. |

Normal describes the scope of this screen. The trained model evaluates AF from
ECG and does not classify general health or diagnose emergencies. Live emergency
classification requires representative labelled data and separate validation.

## Demonstration

Open the [offline dashboard preview](research/results/dashboard-preview.html)
to switch between the recorded comparison ECG, recorded AF ECG, simulated
emergency, unavailable signal, and outage scenarios before wiring the boards.

Once the boards are wired, type these commands on Node 1 at 115200 baud,
followed by Enter:

| Command | Input and expected display |
| --- | --- |
| `replay-n` | The device evaluates a held-out comparison ECG with simulated ancillary inputs. Expect Normal after the first 30-second window. |
| `replay-af` | The device evaluates a held-out AF ECG with simulated ancillary inputs. Expect Warning after the first 30-second window. |
| `demo-emergency` | Node 1 supplies a synthetic critical pulse and SpO2 input pair to the local demo rule. Expect Emergency with a simulation label on the next condition update. |
| `live` | Returns to physical sensors and clears the emergency demo. For USB bench work, use an ECG simulator or replay and keep body electrodes disconnected. |

The condition-first protocol requires both new builds. Use the
[firmware and bench guide](firmware/monitor/README.md) for build and test
commands, and the [research guide](research/README.md) for dataset citations
and offline AF evaluation. Actual sensor readings and LoRa timings still
require the wired bench test.
