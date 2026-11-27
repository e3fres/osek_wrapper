# osek_freertos

The OSEK/VDX OS 2.2.3 API (tasks, events, resources, alarms, ISRs, hooks) on
top of ESP-IDF's FreeRTOS, as a reusable ESP-IDF component. First target is
the ESP32-C6.

**Status:** plan approved, implementation not started. See [docs/plan.md](docs/plan.md) for the design,
phases and open questions.

## Build environment

- ESP-IDF v6.0 (`~/projects/esp32/esp-idf`) for target builds (`idf.py`)
- Bazel 8.4.2 (via Bazelisk, `.bazelversion`) for host tests: `bazel test //...`
