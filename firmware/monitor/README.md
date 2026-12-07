# Integrated two-node monitor

Node 1 uses the established sensor and SX1278 wiring in the top-level README. Node 2 uses the same SPI pin map and hosts a local access point. Both roles use ESP-IDF 6.1 and target the classic ESP32. The earlier radio_bringup project is independent.

## Local builds

Run from this directory in an ESP-IDF terminal. These commands compile locally.

~~~powershell
idf.py -B build-patient -DVITALHOP_ROLE=1 build
idf.py -B build-phc -DVITALHOP_ROLE=2 build
~~~

## Bench operation after wiring

Use the patient image on COM10 and PHC image on COM13. The dashboard is at http://192.168.4.1/ on the VitalHop-PHC access point with the bench password VitalHopBench. Use dummy patient identifiers. The receiver keeps its latest 48 accepted packets in RAM. The CSV download and event view cover that rolling interval. A full experiment uses serial logging on the computer.

All UART commands use 115200 baud and end with a newline. On the patient, periodic, fifo and latest select the trial policy and clear its queue counters. The default is latest. replay-n and replay-af select recorded 30-second held-out ECG fixtures. live restores the ADC source. Replay uses a held-out ECG and simulated optical and temperature availability. demo-emergency injects synthetic critical inputs before the local decision rule. Every demo report is labelled in the PHC list and history. The model computes its own score for the selected waveform. Repeated replay windows can cross the fixture boundary. For parity use the first complete window after switching source. Lead-off or unreliable signal clears the current live screen.

On the PHC, offline and online suppress and restore reception at the application layer for repeatable outage trials. drop-ack suppresses one acknowledgement after recording the next accepted packet. The patient supports fault-ecg / restore-ecg and fault-temp / restore-temp for controlled fault injection. Test physical disconnection separately. Station reachability expires after 6.5 seconds. The PHC marks a condition report stale after 6.5 seconds. Node 1 expires the ECG inference after 12 seconds without an assessment.

## Timing and interpretation

Node 1 samples ECG nominally at 256 Hz, averages sample pairs and analyzes 30 seconds at 128 Hz every five seconds. The optical channel requires a valid four-second sensor window. The temperature driver uses single-drop OneWire and checks the scratchpad CRC. Radio snapshots occur every two seconds. Storage consists of one replaceable latest slot and a bounded 24-frame backlog. For a FIFO comparison the backlog contains routine packets and transitions. The radio uses 433.920 MHz, 125 kHz bandwidth, SF7, coding rate 4/5 and nominal +2 dBm. Verify antenna ERP against deployment conditions. The firmware spaces sender transmission starts at least 1.35 seconds apart.

The dashboard displays condition reports and a local patient roster. Normal requires usable inputs and a negative AF screen. Warning is possible AF. The Emergency demonstration uses synthetic inputs and a test rule. Both nodes require version 2 firmware. No sensor values, model scores, names or addresses are serialized over LoRa. Check sensor scaling and optical accuracy against references before making accuracy claims. Data age on the dashboard includes known age at dispatch and elapsed receiver time, with on-air transit omitted. Sender ACK RTT includes receiver turnaround. Browser fetch-and-update timing includes the local HTTP requests, and depends on browser scheduling. A wired bench trial is required to establish one-way timing, device inference time, dropout behavior, and recovery distributions.

## Patient web monitor

Connect to **VitalHop-Patient** with password `VitalHopBench` and open http://192.168.4.1/. The patient page shows the demo roster identity, current condition, raw ECG and red/infrared waveforms, pulse, experimental SpO₂, and a 60-poll contact temperature trend. ECG replay is labelled and uses the recorded waveform. Missing signals and rejected readings appear as unavailable. The graphs show the samples acquired by the device. The optical estimate and ECG amplitude have no clinical calibration.

Join **VitalHop-PHC** at the same address to see the PHC roster and received conditions. The two access points are independent. One phone can switch between them, or two clients can view both at once.

### Signal demonstrations

Use Signal input on VitalHop-Patient. Both dashboards label replay and synthetic
scenarios. The patient dashboard replaces sensor charts and readings for
synthetic scenarios. The PHC receives the same condition, reason, and source over
LoRa. Recorded AF uses the existing ECG model. Synthetic vital combinations use
a small nearest-neighbor model with seven labeled teaching examples. Those
examples describe demonstration scenarios and do not establish clinical
thresholds or causes for patient measurements. A reading of 100% alone is the
upper-end comparison scenario, not an emergency. The live ECG heart rate uses
median beat spacing from a four-second ECG window, refreshed about every two
seconds. Rhythm screening uses its separate 30-second window. Unavailable
readings appear as a dash. Real optical readings remain experimental.
