#pragma once
#include <Arduino.h>

// ─── Hardware Identity: ESP32-S3 Super Mini ───────────────────────────────────
#define DEVICE_HARDWARE_NAME    "ESP32-S3 Super Mini"
#define PENDANT_DEVICE_ID       "ESP32S3-SUPERMINI"
#define FIRMWARE_VERSION        "3.1.0-sd-wifi-gpio"

// ─── Verified GPIO Wiring (Raw GPIO Numbers — No XIAO D-pin Aliases) ─────────
// INMP441 Digital I2S Microphone (3V3, GND, L/R -> GND Left Channel):
#define PIN_I2S_BCLK            2    // SCK / BCLK
#define PIN_I2S_WS              4    // WS / LRCLK
#define PIN_I2S_DIN             5    // SD / Serial Data Out from INMP441
#define PIN_I2S_DOUT            -1   // RX only

// Blue 3.3V SPI MicroSD Breakout (3V3, GND, 16GB FAT32 microSDHC):
#define PIN_SD_SCK              7    // CLK / SCK
#define PIN_SD_MISO             8    // MISO / DO
#define PIN_SD_MOSI             9    // MOSI / DI
#define PIN_SD_CS               10   // CS / SS
#define SD_SPI_FREQ_HZ          4000000 // Conservative 4 MHz for breadboard wiring reliability

// Recording Status LED (Configurable pin & polarity — avoid GPIO 2 used by INMP441 BCLK)
// Default wiring: GPIO 1 -> 220-ohm resistor -> LED anode (+), LED cathode (-) -> GND.
// Change PIN_STATUS_LED / STATUS_LED_ACTIVE_HIGH if using active-LOW or another free GPIO (e.g. 11/12/13).
#define PIN_STATUS_LED          1
#define STATUS_LED_ACTIVE_HIGH  1

// Physical Stop Switch / Push Button (Configurable pin & polarity — avoids strapping pins 0,3,45,46)
// Default wiring: Momentary push button or switch between GPIO 6 and GND (uses internal INPUT_PULLUP).
// IMPORTANT: Must signal this GPIO pin while ESP32 still has power; NEVER wire in series with 3V3/5V power.
#define PIN_STOP_SWITCH         6
#define STOP_SWITCH_ACTIVE_LOW  1
#define STOP_SWITCH_DEBOUNCE_MS 60

// Battery ADC is NOT wired on USB bench setup (reported honestly as unsupported)
#define BATTERY_TELEMETRY_SUPPORTED 0

// ─── Audio Recording Parameters ───────────────────────────────────────────────
#define AUDIO_SAMPLE_RATE       16000
#define AUDIO_CHANNELS          1
#define AUDIO_BITS_PER_SAMPLE   16
#define BYTES_PER_SAMPLE        (AUDIO_BITS_PER_SAMPLE / 8)
#define BYTES_PER_SECOND        (AUDIO_SAMPLE_RATE * AUDIO_CHANNELS * BYTES_PER_SAMPLE) // 32,000 B/s
#define WAV_HEADER_BYTES        44

// 10-second verification test: exact 160,000 samples = 320,000 PCM bytes + 44B = 320,044 B
#define TEST_RECORD_SECONDS     10
#define TEST_TARGET_SAMPLES     (AUDIO_SAMPLE_RATE * TEST_RECORD_SECONDS) // 160,000

// Continuous manual recording ceiling (300s = 5 min = ~9.6 MB WAV, matches Gemini backend upload limit)
#define MAX_RECORDING_SEC       300
#define MAX_RECORDING_SAMPLES   (AUDIO_SAMPLE_RATE * MAX_RECORDING_SEC)

// Minimum microSD free space required before starting and floor during capture
#define MIN_FREE_BYTES_START    1048576ULL // 1 MB
#define MIN_FREE_BYTES_ABORT    524288ULL  // 512 KB

// Directory and temp file paths on FAT32 microSD
#define SD_RECORDINGS_DIR       "/recordings"
#define SD_TEMP_WAV_PATH        "/recordings/.recording_active.tmp"
#define SD_PROBE_TMP_PATH       "/recordings/.sd_probe.tmp"

// ─── Wi-Fi SoftAP Configuration ───────────────────────────────────────────────
#define WIFI_AP_SSID            "AmbientPendant-WiFi"
#define WIFI_AP_PASS            "pendant123"
#define WIFI_HTTP_PORT          80
