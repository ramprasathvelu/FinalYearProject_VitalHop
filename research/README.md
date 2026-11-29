# VitalHop AF screening and recovery evaluation

## Datasets and question

The classifier screens single-lead ECG windows for possible atrial fibrillation. Pulse, estimated SpO₂ and contact temperature remain on the sender. Training and internal testing use the [Long Term AF Database v1.0.0](https://physionet.org/content/ltafdb/1.0.0/). External evaluation uses the [MIT-BIH Atrial Fibrillation Database v1.0.0](https://physionet.org/content/afdb/1.0.0/). Cite each dataset's original publications and the PhysioNet citation listed on its landing page. Review each source's data license before redistribution. Raw data and the local environment are excluded from version control.

## Reproduce the offline analysis

From the project root, create a Python 3.11 environment, install research/environment.txt, then run the following commands with that environment active and a native Windows GCC on PATH.

~~~powershell
python research/download.py
gcc -O2 -shared firmware/monitor/main/features.c -o research/data/features.dll
python research/train.py
python research/report.py
~~~

The training script uses seed 2026, one recorded ECG lead, one recording per grouping key, 58 training, 13 validation and 13 held-out LTAFDB records. Subject independence beyond available recording identifiers is unverified. AFDB records 00735 and 03665 lack waveforms and are excluded. Training considers up to 384 uniformly spaced starts per recording from the five-second grid, each containing 30 seconds. This reduces computation and avoids giving longer recordings disproportionate weight. Report the sampling rule and window counts with all performance results.

A window must have a single eligible annotated rhythm from beginning to end. AFIB is positive, N is the negative reference, and mixed, unknown or other rhythms are excluded. The negative class represents the annotated comparison rhythm. It does not establish general health or performance on every arrhythmia. Detection failure causes abstention. Coverage and exclusions per record are in results/metrics.json. AFDB waveforms are resampled to 128 Hz using a polyphase filter. The hardware averages successive ADC samples at a nominal 256 Hz to obtain a 128 Hz stream. Both paths share the C window detector and feature implementation.

Derivative-energy peak detection uses a 250 ms refractory period. The six interval features are median RR, RR standard deviation, RMS successive difference, fraction of successive differences above 50 ms, median absolute successive difference, and RR median absolute deviation divided by median RR. Reference beat matching uses a 19-sample tolerance at 128 Hz on records containing beat labels. Model training reads waveform-derived features; rhythm annotations supply labels.

The network has six standardized inputs, eight ReLU hidden units and a sigmoid output. Training uses class-balanced sample weights, Adam, batches of 128, and validation average precision for early stopping. Validation F1 selects the decision threshold for each model. A balanced logistic regression provides the baseline. Both have the same input and evaluation splits. Report frozen performance on both test sets including recording-level bootstrap intervals. Float32 MLP weights, biases, scaler and threshold are exported to the firmware. The computation is small enough to run directly in C on the classic ESP32. Candidate windows come from long AF-enriched recordings. Results describe the sampled database windows and require separate evaluation on AD8232 signals.

## Evidence for the paper

- splits.json identifies the exact recordings. metrics.json records coverage, exclusions, detector counts, model thresholds and confusion matrices. The prediction CSVs contain a row for each accepted window.
- performance.csv contains sensitivity, specificity, precision and F1 with 95% bootstrap intervals. af-performance.png compares F1 on the two test sets. Use the actual baseline comparison, including when logistic regression performs better.
- replay.json identifies the two stored held-out fixtures, original offsets, desktop features and scores. The receiver labels recorded ECG and synthetic emergency demonstrations separately from live acquisition. Emergency is a simulation outcome and is excluded from the AF model metrics.
- For later wired experiments, install the training environment or just pyserial for capture. Run python research/bench.py --runs 30 --output trial.csv with the two monitors closed. The harness uses COM9 and COM10, introduces software-controlled outages and faults, and writes both serial streams with monotonic host timestamps. Run python research/bench_report.py trial.csv to derive per-run and aggregate results. Report censored trials and their total alongside observed recovery quantiles.
- A receiver clock and sender clock are separate. UART clock exchanges estimate host offsets and round-trip alignment bounds. Quoted one-way delays must include alignment uncertainty and calibration age. ACK RTT includes intentional receiver turnaround. Nominal LoRa airtime is calculated from payload length and modem settings. Physical channel occupancy and power draw require independent instrumentation.

The offline classification results and future hardware results belong in separate tables. Hardware measurements include optical reference checks, temperature reference checks, ADC sampling gaps, inference latency, memory use, ACK RTT, recovery delay, traffic cost and duplicate suppression. The PHC dashboard includes the transmitted condition, source, freshness and link state.

## ECG replay attribution

The firmware bundles two extracted 30-second waveform segments from record 119
of the Long Term AF Database v1.0.0 by George Moody and Steven Swiryn. The
segments are converted to integer arrays for replay. Offsets are listed in
results/replay.json. The dataset is available under the [Open Data Commons
Attribution License v1.0](https://opendatacommons.org/licenses/by/1-0/).

Source: https://doi.org/10.13026/C2QG6Q
The reference rhythm annotations were contributed by MEDICALgorithmics Ltd,
Warsaw, Poland, with efforts coordinated by Michal Tadeusiak. See the database
landing page above for the original paper and PhysioNet citations.
