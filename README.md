# VitalHop

Multi-hop LoRa network for offline patient vital-sign monitoring using edge AI.

## Problem statement

Remote patient monitoring often depends on internet or cellular connectivity, which may be intermittent or unavailable in rural, remote, and disaster-affected areas. A patient node can also be beyond direct radio range of the nearest Primary Health Centre (PHC). Continuously sending raw sensor samples over a low-bandwidth LoRa link consumes airtime that urgent alerts need.

## Proposed solution

VitalHop processes vital signs on an ESP32 patient node and uses a lightweight TinyML model to classify patient status. It sends compact event packets over a multi-hop LoRa network to a PHC gateway. Staff can view the latest readings, alerts, and event history on a dashboard over local Wi-Fi without internet access.

## Objectives

- Acquire heart rate, oxygen saturation (SpO₂), ECG, and temperature, and detect missing or poor-quality readings.
- Classify patient status on the ESP32 and give emergency events precedence over warning and routine traffic.
- Deliver events through LoRa relays and recover from temporary link or relay outages.
- Provide an offline monitoring dashboard and evaluate the prototype's classification and communication performance.

## Methodology

```text
Sensors → Patient ESP32 → Relay A → Relay B → PHC gateway → Local dashboard
```

1. **Acquire and validate signals.** Use a MAX30102 for heart rate and SpO₂, an AD8232 for ECG, and a DS18B20 for temperature. Timestamp samples, check signal quality, and extract features on the patient node.
2. **Classify patient status.** Train and evaluate a lightweight model using labelled data whose features match the sensors, then deploy it on the ESP32. Map Emergency to P0, Warning to P1, and Normal to P2. Flag invalid readings as unknown or as sensor faults.
3. **Transmit and forward events.** Send a compact packet with an event ID, patient ID, timestamp, status, priority, and selected vital values. Use acknowledgements, bounded retries, a hop limit, and duplicate suppression. Try an alternate route when available and buffer eligible events when no route is available.
4. **Display and evaluate.** Record events at the PHC gateway and serve the dashboard over local Wi-Fi. Compare direct and multi-hop delivery, measure packet delivery ratio and latency by priority, and test recovery after a relay outage. Evaluate the model on held-out data and measure inference latency on the ESP32.

## Prototype status

Phase 1 documented a four-node Wokwi simulation, single-hop LoRa bench communication, and acknowledgement and retry experiments. Integrated sensing, on-device classification, multi-hop hardware delivery, and the offline dashboard are planned work. The classifier is intended to provide experimental status estimates for the prototype.
