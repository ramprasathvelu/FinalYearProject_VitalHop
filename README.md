# VitalHop

Freshness-aware offline vital-sign monitoring over two-node LoRa.

## Problem Statement

In places with unreliable internet or cellular coverage, a monitoring station can receive vital-sign readings over a direct LoRa link. Two failures can make the display misleading: the station can keep showing an old value during a link outage, and a new packet can contain a missing or poor-quality measurement. When the link returns, replaying older packets first can also delay the newest usable reading.

**Research question:** After a LoRa outage, does sending the latest sensor snapshot first restore a fresh, usable view faster than oldest-first replay while still delivering retained sensor-fault events?

## Objectives

- Acquire pulse rate, SpO₂, and temperature. Add ECG acquisition and lead-off detection when the ECG module arrives.
- Show the latest reading, its age and quality, and the sender's reachability on an offline dashboard.
- Recover the latest snapshot after an outage while preserving a bounded history of sensor faults and recoveries.
- Compare recovery time, fault-event delivery, and radio airtime across three transmission policies using the same two physical nodes.

## Proposed Solution

One ESP32 acquires and checks the sensor readings. It sends compact snapshots and fault events over a direct LoRa link to a second ESP32. The receiver acknowledges accepted packets and serves a dashboard over its local Wi-Fi access point. A phone or laptop can open the dashboard offline.

Measurement quality and node reachability are tracked independently. A connected node can report a sensor fault. If packets stop arriving, the dashboard shows **Node unreachable — cause unknown** and marks old readings as stale. A fresh snapshot may still contain an invalid channel, which remains flagged until that sensor produces a usable reading.

## Methodology

1. **Acquire and validate.** Sample pulse, SpO₂, and temperature on the sender. Track sample time and validity per channel. Add ECG acquisition and lead-off status after bench verification of the incoming module.
2. **Send and acknowledge.** Use compact packets with a session ID, sequence number or stable event ID, sample age, and per-channel validity. Use bounded retries and deduplicate events by ID at the receiver. Use sender uptime to track sample age during the bench tests and start a new session after a reboot.
3. **Recover after link loss.** Keep the latest snapshot in a replaceable slot and retain fault and recovery events in a separate bounded queue. Send the latest snapshot first when delivery resumes. Then replay retained events while allowing live updates to continue. Record queue overflow and append delayed events to history without rolling back the current reading.
4. **Display offline.** Start with receiver serial output, then host a local dashboard showing the value, age, channel quality, node reachability, and event history.
5. **Evaluate using the same hardware.** Compare periodic updates without replay, ACK/retry with oldest-first (FIFO) replay, and latest-snapshot-first recovery. Apply the same scripted outages, sensor inputs, radio settings, and buffer budget. Measure time to the first fresh usable reading after restoration, reading age, fault-event recovery, duplicate entries, and airtime including ACKs and retries. Record how many routine samples were superseded.

## Block Diagram

```text
 Pulse / SpO₂ sensor    Temperature sensor    ECG module (pending)
          │                     │                    │
          └─────────────────────┼────────────────────┘
                                ▼
               NODE 1 — Patient sensor node
             ESP32: acquire, validate, and buffer
                         SX1278 + antenna
                                ⇅
                  Direct LoRa data packets and ACKs
                                ⇅
                         SX1278 + antenna
               NODE 2 — Monitoring station
             ESP32: receive, deduplicate, track age
                                │
                     Local Wi-Fi access point
                                ▼
           Phone/laptop dashboard: values, age, faults, history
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
| AD8232 ECG (pending) | OUT → GPIO 34 (ADC1), LO+ → GPIO 32, LO− → GPIO 33 | For the expected 3.3 V breakout, connect 3.3 V and GND. Verify breakout markings and the ADC signal range. Use a simulator or recorded data for bench evaluation. |

Use a common ground for the ESP32 and connected modules **within each node**. Node 2 needs its own power and radio connections. The nodes communicate wirelessly.

## Components Required

| Component | Quantity | Availability and use |
| --- | ---: | --- |
| ESP32 boards | 2 | Available. One sender and one receiver. |
| LoRa modules | 2 | Available. One per ESP32. |
| Matching LoRa antennas | 2 | Available. One per radio. |
| Pulse and SpO₂ sensor | 1 | Available. Confirm the breakout model. |
| Temperature sensor | 1 | Available. Confirm the sensor model. |
| ECG module | 1 | On the way. Development can start with pulse, SpO₂, and temperature. |
| Jumper wires | As needed | Available. |
| 4.7 kΩ resistor | 1 if required | Check whether the temperature module already includes a pull-up. |
| USB cables and power sources | 2 sets | Use existing cables and supplies for programming and bench power. |
| Phone or laptop | 1 | Use an existing device to view the dashboard. |

The current build target is a two-node engineering prototype. The earlier single-hop LoRa and ACK/retry experiments provide the radio starting point. The sensor integration, outage recovery comparison, and local dashboard are the deliverables for this version.
