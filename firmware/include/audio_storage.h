#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <ESP_I2S.h>
#include <vector>
#include <algorithm>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"
#include "wav_header.h"

struct RecordingEntry {
    String id;
    String filename;
    String path;
    uint32_t fileSizeBytes;
    uint32_t pcmBytes;
    double durationSeconds;
};

enum RecorderMode {
    MODE_IDLE = 0,
    MODE_RECORDING = 1,
    MODE_ERROR = 2
};

class PendantAudioSdManager {
public:
    static PendantAudioSdManager& instance() {
        static PendantAudioSdManager mgr;
        return mgr;
    }

    SemaphoreHandle_t sdMutex() { return _sdMutex; }

    bool lockSd(TickType_t timeoutTicks = pdMS_TO_TICKS(2000)) {
        if (!_sdMutex) return true;
        return xSemaphoreTake(_sdMutex, timeoutTicks) == pdTRUE;
    }

    void unlockSd() {
        if (_sdMutex) xSemaphoreGive(_sdMutex);
    }

    /**
     * Initializes configurable Recording Status LED and debounced Physical Stop Switch GPIOs.
     * Ensures LED starts OFF cleanly on boot.
     */
    void initControls() {
        pinMode(PIN_STATUS_LED, OUTPUT);
        setStatusLed(false);

        pinMode(PIN_STOP_SWITCH, STOP_SWITCH_ACTIVE_LOW ? INPUT_PULLUP : INPUT_PULLDOWN);
        delay(5);
        _lastRawSwitchActive = readRawSwitchActive();
        _debouncedSwitchActive = _lastRawSwitchActive;
        _prevDebouncedSwitchActive = _lastRawSwitchActive;
        _lastDebounceMs = millis();

        Serial.printf("[CTRL] Status LED: GPIO%d (active %s) | Stop Switch: GPIO%d (active %s, %u ms debounce)\n",
            PIN_STATUS_LED, STATUS_LED_ACTIVE_HIGH ? "HIGH" : "LOW",
            PIN_STOP_SWITCH, STOP_SWITCH_ACTIVE_LOW ? "LOW / INPUT_PULLUP" : "HIGH / INPUT_PULLDOWN",
            (unsigned int)STOP_SWITCH_DEBOUNCE_MS);
        Serial.println("[CTRL] NOTE: Stop switch must signal GPIO while power remains on (never cut 3V3/5V power).");
    }

    /**
     * Polls and debounces the physical stop switch from loop().
     * Only active transitions while capture is running request stop; repeated presses are harmless.
     */
    void pollPhysicalStopSwitch() {
        bool rawActive = readRawSwitchActive();
        unsigned long now = millis();

        if (rawActive != _lastRawSwitchActive) {
            _lastRawSwitchActive = rawActive;
            _lastDebounceMs = now;
        }

        if ((now - _lastDebounceMs) >= STOP_SWITCH_DEBOUNCE_MS) {
            if (rawActive != _debouncedSwitchActive) {
                _debouncedSwitchActive = rawActive;
                // Trigger stop only on an intentional press while recording is active
                if (_debouncedSwitchActive && !_prevDebouncedSwitchActive &&
                    _mode == MODE_RECORDING && _fileOpenedAndCapturing && !_stopRequested) {
                    Serial.printf("[CTRL] Physical stop switch pressed on GPIO%d -> finalizing WAV.\n", PIN_STOP_SWITCH);
                    requestStop();
                }
                _prevDebouncedSwitchActive = _debouncedSwitchActive;
            }
        }
    }

    void setStatusLed(bool on) {
        _ledOn = on;
        int level = STATUS_LED_ACTIVE_HIGH ? (on ? HIGH : LOW) : (on ? LOW : HIGH);
        digitalWrite(PIN_STATUS_LED, level);
    }

    /**
     * Mounts FAT32 microSD on explicit SPI pins (SCK=7, MISO=8, MOSI=9, CS=10)
     * with NO automatic formatting, then performs a small non-destructive write/read check.
     */
    bool initStorage() {
        if (!_sdMutex) {
            _sdMutex = xSemaphoreCreateMutex();
        }
        if (!_startConfirmSem) {
            _startConfirmSem = xSemaphoreCreateBinary();
        }
        if (!lockSd(pdMS_TO_TICKS(5000))) return false;

        _sdMounted = false;
        _sdReadWriteOk = false;
        _sdError = "";
        _cardTypeName = "NONE";
        _totalBytes = 0;
        _usedBytes = 0;

        SD.end();
        _sdSpi.end();
        _sdSpi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
        pinMode(PIN_SD_CS, OUTPUT);
        digitalWrite(PIN_SD_CS, HIGH);

        Serial.printf("[SD] Mounting microSD (SCK=%d, MISO=%d, MOSI=%d, CS=%d @ %u Hz, auto-format=OFF)...\n",
            PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS, (unsigned int)SD_SPI_FREQ_HZ);

        // format_if_empty MUST remain false so existing card contents are never erased automatically
        if (!SD.begin(PIN_SD_CS, _sdSpi, SD_SPI_FREQ_HZ, "/sd", 8, false)) {
            _sdError = "MicroSD card missing or failed to mount. Check card insertion, FAT32 format, 3.3V power, and SPI pins (7,8,9,10).";
            Serial.println("[SD] ERROR: " + _sdError);
            unlockSd();
            return false;
        }

        uint8_t cardType = SD.cardType();
        if (cardType == CARD_NONE) {
            _sdError = "No microSD card detected in slot (CARD_NONE).";
            Serial.println("[SD] ERROR: " + _sdError);
            SD.end();
            unlockSd();
            return false;
        }

        if (cardType == CARD_MMC) _cardTypeName = "MMC";
        else if (cardType == CARD_SD) _cardTypeName = "SDSC";
        else if (cardType == CARD_SDHC) _cardTypeName = "SDHC";
        else _cardTypeName = "UNKNOWN";

        _totalBytes = SD.totalBytes();
        _usedBytes = SD.usedBytes();
        _sdMounted = true;

        Serial.printf("[SD] Card detected: %s | Card Size: %.1f MB | FS Total: %.1f MB | Used: %.1f MB\n",
            _cardTypeName.c_str(),
            SD.cardSize() / (1024.0 * 1024.0),
            _totalBytes / (1024.0 * 1024.0),
            _usedBytes / (1024.0 * 1024.0));

        if (!SD.exists(SD_RECORDINGS_DIR)) {
            if (!SD.mkdir(SD_RECORDINGS_DIR)) {
                _sdError = "Failed to create /recordings directory on microSD.";
                Serial.println("[SD] ERROR: " + _sdError);
                unlockSd();
                return false;
            }
        }

        if (SD.exists(SD_TEMP_WAV_PATH)) {
            Serial.println("[SD] WARN: Removing incomplete temp capture file from previous interrupted session.");
            SD.remove(SD_TEMP_WAV_PATH);
        }

        // Small non-destructive write + read verification without touching existing user WAVs
        const char* probePayload = "PENDANT_SD_RW_VERIFY_16KHZ\n";
        const size_t probeLen = strlen(probePayload);
        if (SD.exists(SD_PROBE_TMP_PATH)) SD.remove(SD_PROBE_TMP_PATH);

        File wf = SD.open(SD_PROBE_TMP_PATH, FILE_WRITE);
        if (!wf) {
            _sdError = "MicroSD cannot be written (failed to open probe file).";
            Serial.println("[SD] ERROR: " + _sdError);
            unlockSd();
            return false;
        }
        size_t wBytes = wf.write((const uint8_t*)probePayload, probeLen);
        wf.flush();
        wf.close();

        if (wBytes != probeLen) {
            SD.remove(SD_PROBE_TMP_PATH);
            _sdError = "MicroSD write test failed (short write / check power or card health).";
            Serial.println("[SD] ERROR: " + _sdError);
            unlockSd();
            return false;
        }

        File rf = SD.open(SD_PROBE_TMP_PATH, FILE_READ);
        char readBuf[64] = {0};
        size_t rBytes = rf ? rf.readBytes(readBuf, probeLen) : 0;
        if (rf) rf.close();
        SD.remove(SD_PROBE_TMP_PATH);

        if (rBytes != probeLen || memcmp(readBuf, probePayload, probeLen) != 0) {
            _sdError = "MicroSD read-back verification mismatch (check MISO/MOSI wiring).";
            Serial.println("[SD] ERROR: " + _sdError);
            unlockSd();
            return false;
        }

        _sdReadWriteOk = true;
        Serial.println("[SD] Read/Write verification PASSED cleanly.");
        scanRecordingsLocked();
        unlockSd();
        return true;
    }

    /**
     * Initializes INMP441 I2S microphone using verified ESP32 Core v3 <ESP_I2S.h> API:
     * 16 kHz, 32-bit standard slot, mono left channel (L/R tied to GND).
     */
    bool initI2S() {
        _micOk = false;
        Serial.printf("[I2S] Initializing INMP441 (BCLK=GPIO%d, WS=GPIO%d, SD=GPIO%d, Left Mono)...\n",
            PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DIN);

        microphone.setPins(PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DOUT, PIN_I2S_DIN);
        if (!microphone.begin(
            I2S_MODE_STD,
            AUDIO_SAMPLE_RATE,
            I2S_DATA_BIT_WIDTH_32BIT,
            I2S_SLOT_MODE_MONO,
            I2S_STD_SLOT_LEFT
        )) {
            _micError = "INMP441 I2S initialization failed (verify GPIO 2, 4, 5).";
            Serial.println("[I2S] ERROR: " + _micError);
            return false;
        }

        int32_t warmBuf[256];
        for (int k = 0; k < 10; k++) {
            microphone.readBytes((char*)warmBuf, sizeof(warmBuf));
        }

        _micOk = true;
        _micError = "";
        Serial.println("[I2S] Microphone ready (16kHz 32-bit slot -> signed 16-bit PCM).");
        return true;
    }

    void logMicDiagnosticSample() {
        if (!_micOk || _mode == MODE_RECORDING) return;
        int32_t rawBuf[512];
        size_t bytesRead = microphone.readBytes((char*)rawBuf, sizeof(rawBuf));
        size_t samples = bytesRead / sizeof(int32_t);
        if (samples == 0) {
            Serial.println("[MIC] Read 0 samples (check BCLK/WS wiring).");
            return;
        }
        int32_t peak = 0;
        int64_t sumSq = 0;
        for (size_t i = 0; i < samples; i++) {
            int32_t s = rawBuf[i] >> 16;
            if (s > 32767) s = 32767;
            if (s < -32768) s = -32768;
            int16_t s16 = (int16_t)s;
            int32_t a = abs((int32_t)s16);
            if (a > peak) peak = a;
            sumSq += (int64_t)s16 * s16;
        }
        double rms = sqrt((double)sumSq / samples);
        Serial.printf("[MIC] Diagnostic 512 samples -> Peak: %d / 32767 | RMS: %.1f\n", (int)peak, rms);
    }

    /**
     * Starts recording and waits until the capture task confirms the temp WAV file was opened,
     * header written, I2S capture began, and the status LED turned ON (or failed with an error).
     */
    bool startRecording(size_t targetSamples, String& outError, String& outSessionId) {
        if (_mode == MODE_RECORDING) {
            outError = "Recording already in progress.";
            return false;
        }
        if (!_sdMounted || !_sdReadWriteOk) {
            outError = _sdError.length() > 0 ? _sdError : "MicroSD card is missing or cannot be written.";
            return false;
        }
        if (!_micOk) {
            outError = _micError.length() > 0 ? _micError : "INMP441 microphone is not initialized.";
            return false;
        }

        uint64_t freeB = freeBytes();
        if (freeB < MIN_FREE_BYTES_START) {
            outError = "Insufficient microSD free space (<1 MB available).";
            return false;
        }

        if (!lockSd(pdMS_TO_TICKS(3000))) {
            outError = "MicroSD storage busy; try again.";
            return false;
        }

        scanRecordingsLocked();
        _nextSeqNumber++;
        char idBuf[24];
        snprintf(idBuf, sizeof(idBuf), "REC_%04u", (unsigned int)_nextSeqNumber);
        String nextId = String(idBuf);
        String candidatePath = String(SD_RECORDINGS_DIR) + "/" + nextId + ".WAV";
        while (SD.exists(candidatePath)) {
            _nextSeqNumber++;
            snprintf(idBuf, sizeof(idBuf), "REC_%04u", (unsigned int)_nextSeqNumber);
            nextId = String(idBuf);
            candidatePath = String(SD_RECORDINGS_DIR) + "/" + nextId + ".WAV";
        }
        unlockSd();

        _targetSamples = targetSamples;
        _pendingSessionId = nextId;
        _pendingFinalPath = candidatePath;
        _samplesRecorded = 0;
        _stopRequested = false;
        _fileOpenedAndCapturing = false;
        _errorMessage = "";

        if (_startConfirmSem) {
            xSemaphoreTake(_startConfirmSem, 0); // Drain any stale token
        }

        BaseType_t ok = xTaskCreatePinnedToCore(
            recordTaskTrampoline,
            "pendantRecTask",
            8192,
            this,
            2,
            &_recTaskHandle,
            0
        );

        if (ok != pdPASS) {
            outError = "Failed to start capture task.";
            _mode = MODE_ERROR;
            setStatusLed(false);
            return false;
        }

        // Confirm file opened + capture actually started before replying success to PWA/UI
        if (_startConfirmSem && xSemaphoreTake(_startConfirmSem, pdMS_TO_TICKS(2500)) != pdTRUE) {
            outError = "Timed out waiting for microSD capture start.";
            return false;
        }

        if (!_fileOpenedAndCapturing) {
            outError = _errorMessage.length() > 0 ? _errorMessage : "Failed to open recording file on microSD.";
            return false;
        }

        outSessionId = nextId;
        return true;
    }

    bool requestStop() {
        if (_mode != MODE_RECORDING) return false;
        _stopRequested = true;
        return true;
    }

    std::vector<RecordingEntry> listRecordings() {
        std::vector<RecordingEntry> copy;
        if (lockSd(pdMS_TO_TICKS(2000))) {
            if (_sdMounted) scanRecordingsLocked();
            copy = _recordings;
            unlockSd();
        }
        return copy;
    }

    bool resolveRecordingPath(const String& idOrFilename, String& outFilename, String& outPath) {
        if (idOrFilename.indexOf("..") >= 0 || idOrFilename.indexOf('/') >= 0 || idOrFilename.length() == 0) {
            return false;
        }
        String candidateUpper = idOrFilename;
        if (!candidateUpper.endsWith(".WAV") && !candidateUpper.endsWith(".wav")) {
            candidateUpper += ".WAV";
        }
        if (SD.exists(String(SD_RECORDINGS_DIR) + "/" + idOrFilename)) {
            outFilename = idOrFilename;
            outPath = String(SD_RECORDINGS_DIR) + "/" + idOrFilename;
            return true;
        }
        if (SD.exists(String(SD_RECORDINGS_DIR) + "/" + candidateUpper)) {
            outFilename = candidateUpper;
            outPath = String(SD_RECORDINGS_DIR) + "/" + candidateUpper;
            return true;
        }
        return false;
    }

    bool deleteRecordingByFilename(const String& fname, String& outError) {
        if (_mode == MODE_RECORDING) {
            outError = "Cannot delete files while recording is active.";
            return false;
        }
        if (fname.indexOf("..") >= 0 || fname.indexOf('/') >= 0 || fname.length() == 0) {
            outError = "Invalid filename.";
            return false;
        }
        if (!_sdMounted) {
            outError = "MicroSD is not mounted.";
            return false;
        }

        String path = String(SD_RECORDINGS_DIR) + "/" + fname;
        if (!lockSd(pdMS_TO_TICKS(3000))) {
            outError = "Storage busy.";
            return false;
        }

        bool existed = SD.exists(path);
        bool removed = existed ? SD.remove(path) : false;
        if (removed) {
            _usedBytes = SD.usedBytes();
            scanRecordingsLocked();
        }
        unlockSd();

        if (!existed) {
            outError = "Recording not found.";
            return false;
        }
        if (!removed) {
            outError = "Failed to delete recording from microSD.";
            return false;
        }
        Serial.printf("[SD] Deleted recording per explicit user command: %s\n", path.c_str());
        return true;
    }

    // Status getters
    RecorderMode mode() const { return _mode; }
    bool isRecording() const { return _mode == MODE_RECORDING; }
    bool isFileOpenedAndCapturing() const { return _mode == MODE_RECORDING && _fileOpenedAndCapturing; }
    bool isLedOn() const { return _ledOn; }
    bool isSdMounted() const { return _sdMounted; }
    bool isSdReadWriteOk() const { return _sdReadWriteOk; }
    bool isMicOk() const { return _micOk; }
    String cardTypeName() const { return _cardTypeName; }
    String sdError() const { return _sdError; }
    String micError() const { return _micError; }
    String errorMessage() const { return _errorMessage; }
    uint64_t totalBytes() const { return _totalBytes; }
    uint64_t usedBytes() const { return _usedBytes; }
    uint64_t freeBytes() const { return (_totalBytes >= _usedBytes) ? (_totalBytes - _usedBytes) : 0; }
    size_t samplesRecorded() const { return _samplesRecorded; }
    size_t targetSamples() const { return _targetSamples; }
    uint32_t elapsedMs() const { return (_mode == MODE_RECORDING && _fileOpenedAndCapturing) ? (millis() - _recStartMs) : 0; }
    String lastPublishedId() const { return _lastPublishedId; }
    String lastPublishedFilename() const { return _lastPublishedFilename; }
    uint32_t lastWavBytes() const { return _lastWavBytes; }
    double lastDurationSec() const { return _lastDurationSec; }

private:
    PendantAudioSdManager() : _sdSpi(FSPI) {}

    bool readRawSwitchActive() const {
        int val = digitalRead(PIN_STOP_SWITCH);
        return STOP_SWITCH_ACTIVE_LOW ? (val == LOW) : (val == HIGH);
    }

    static void recordTaskTrampoline(void* arg) {
        static_cast<PendantAudioSdManager*>(arg)->runRecordTask();
    }

    void scanRecordingsLocked() {
        _recordings.clear();
        uint32_t maxSeq = _nextSeqNumber;
        File dir = SD.open(SD_RECORDINGS_DIR);
        if (!dir || !dir.isDirectory()) return;

        File entry = dir.openNextFile();
        while (entry) {
            if (!entry.isDirectory()) {
                String rawName = String(entry.name());
                int slashPos = rawName.lastIndexOf('/');
                String fname = (slashPos >= 0) ? rawName.substring(slashPos + 1) : rawName;

                if (!fname.startsWith(".") && (fname.endsWith(".WAV") || fname.endsWith(".wav"))) {
                    uint32_t sz = (uint32_t)entry.size();
                    if (sz >= WAV_HEADER_BYTES) {
                        RecordingEntry item;
                        item.filename = fname;
                        item.path = String(SD_RECORDINGS_DIR) + "/" + fname;
                        item.id = fname.substring(0, fname.length() - 4);
                        item.fileSizeBytes = sz;
                        item.pcmBytes = sz - WAV_HEADER_BYTES;
                        item.durationSeconds = (double)item.pcmBytes / (double)BYTES_PER_SECOND;
                        _recordings.push_back(item);

                        if (fname.startsWith("REC_")) {
                            uint32_t num = (uint32_t)fname.substring(4, fname.length() - 4).toInt();
                            if (num > maxSeq) maxSeq = num;
                        }
                    }
                }
            }
            entry.close();
            entry = dir.openNextFile();
        }
        dir.close();

        // Keep chronological ascending order so index reversal or sort is deterministic after reboot
        std::sort(_recordings.begin(), _recordings.end(), [](const RecordingEntry& a, const RecordingEntry& b) {
            return a.filename < b.filename;
        });

        _nextSeqNumber = maxSeq;
    }

    void failRecording(const String& err, File* openFile, bool cleanupTemp, bool signalStartSem) {
        Serial.println("[REC] ERROR: " + err);
        setStatusLed(false);
        _fileOpenedAndCapturing = false;
        if (openFile && *openFile) {
            openFile->close();
        }
        if (cleanupTemp && lockSd(pdMS_TO_TICKS(2000))) {
            if (SD.exists(SD_TEMP_WAV_PATH)) {
                SD.remove(SD_TEMP_WAV_PATH);
            }
            unlockSd();
        }
        _errorMessage = err;
        _mode = MODE_ERROR;
        _recTaskHandle = nullptr;
        if (signalStartSem && _startConfirmSem) {
            xSemaphoreGive(_startConfirmSem);
        }
    }

    void runRecordTask() {
        _mode = MODE_RECORDING;
        _fileOpenedAndCapturing = false;
        bool signaledStart = false;

        if (!lockSd(pdMS_TO_TICKS(3000))) {
            failRecording("Failed to acquire microSD mutex.", nullptr, false, true);
            vTaskDelete(NULL);
            return;
        }

        if (SD.exists(SD_TEMP_WAV_PATH)) SD.remove(SD_TEMP_WAV_PATH);
        File wavFile = SD.open(SD_TEMP_WAV_PATH, FILE_WRITE);
        if (!wavFile) {
            unlockSd();
            failRecording("Failed to open temp WAV file on microSD.", nullptr, false, true);
            vTaskDelete(NULL);
            return;
        }

        WavHeader header;
        initWavHeader(header, 0);
        size_t hdrWritten = wavFile.write((const uint8_t*)&header, sizeof(WavHeader));
        wavFile.flush();
        unlockSd();

        if (hdrWritten != sizeof(WavHeader)) {
            failRecording("Failed to write 44-byte placeholder WAV header to microSD.", &wavFile, true, true);
            vTaskDelete(NULL);
            return;
        }

        // Brief INMP441 DMA drain before sample 0, then confirm start & turn recording LED ON
        int32_t drainBuf[256];
        microphone.readBytes((char*)drainBuf, sizeof(drainBuf));

        _recStartMs = millis();
        _fileOpenedAndCapturing = true;
        setStatusLed(true);
        signaledStart = true;
        if (_startConfirmSem) {
            xSemaphoreGive(_startConfirmSem);
        }

        const size_t CHUNK_SAMPLES = 512; // 32 ms per chunk
        static int32_t rxBuf[CHUNK_SAMPLES];
        static int16_t pcmBuf[CHUNK_SAMPLES];

        uint32_t totalPcmBytes = 0;
        int32_t peakSample = 0;
        int64_t sumSquares = 0;
        size_t chunksSinceFlush = 0;
        const size_t sampleLimit = (_targetSamples > 0) ? _targetSamples : MAX_RECORDING_SAMPLES;

        Serial.printf("[REC] Started & LED ON -> temp %s (max samples: %u, final: %s)\n",
            SD_TEMP_WAV_PATH, (unsigned int)sampleLimit, _pendingFinalPath.c_str());

        while (!_stopRequested && _samplesRecorded < sampleLimit) {
            size_t remaining = sampleLimit - _samplesRecorded;
            size_t wantSamples = (remaining < CHUNK_SAMPLES) ? remaining : CHUNK_SAMPLES;
            size_t wantBytes = wantSamples * sizeof(int32_t);

            size_t gotBytes = microphone.readBytes((char*)rxBuf, wantBytes);
            size_t gotSamples = gotBytes / sizeof(int32_t);
            if (gotSamples == 0) {
                vTaskDelay(pdMS_TO_TICKS(1));
                continue;
            }

            for (size_t i = 0; i < gotSamples; i++) {
                int32_t scaled = rxBuf[i] >> 16;
                if (scaled > 32767) scaled = 32767;
                if (scaled < -32768) scaled = -32768;
                int16_t s16 = (int16_t)scaled;
                pcmBuf[i] = s16;

                int32_t absS = abs((int32_t)s16);
                if (absS > peakSample) peakSample = absS;
                sumSquares += (int64_t)s16 * s16;
            }

            size_t writeBytes = gotSamples * sizeof(int16_t);
            if (!lockSd(pdMS_TO_TICKS(2000))) {
                failRecording("MicroSD lock timeout during recording.", &wavFile, true, !signaledStart);
                vTaskDelete(NULL);
                return;
            }

            size_t written = wavFile.write((const uint8_t*)pcmBuf, writeBytes);
            chunksSinceFlush++;
            if (chunksSinceFlush >= 30) {
                wavFile.flush();
                chunksSinceFlush = 0;
                uint64_t totalB = SD.totalBytes();
                uint64_t usedB = SD.usedBytes();
                _totalBytes = totalB;
                _usedBytes = usedB;
                if (totalB >= usedB && (totalB - usedB) < MIN_FREE_BYTES_ABORT) {
                    unlockSd();
                    Serial.println("[REC] Low microSD space floor reached; finalizing cleanly.");
                    break;
                }
            }
            unlockSd();

            if (written != writeBytes) {
                failRecording("MicroSD write failure mid-recording (card full or removed).", &wavFile, true, !signaledStart);
                vTaskDelete(NULL);
                return;
            }

            totalPcmBytes += (uint32_t)written;
            _samplesRecorded += gotSamples;
            vTaskDelay(1);
        }

        uint32_t elapsed = millis() - _recStartMs;

        // Finalize WAV header, close temp file, turn LED OFF, then publish atomically
        if (!lockSd(pdMS_TO_TICKS(5000))) {
            failRecording("Failed to lock microSD while finalizing WAV header.", &wavFile, true, false);
            vTaskDelete(NULL);
            return;
        }

        if (totalPcmBytes == 0) {
            wavFile.close();
            SD.remove(SD_TEMP_WAV_PATH);
            unlockSd();
            failRecording("Recording captured 0 audio bytes (check INMP441 wiring).", nullptr, false, false);
            vTaskDelete(NULL);
            return;
        }

        WavHeader finalHeader;
        initWavHeader(finalHeader, totalPcmBytes);
        if (!wavFile.seek(0)) {
            wavFile.close();
            SD.remove(SD_TEMP_WAV_PATH);
            unlockSd();
            failRecording("Failed to seek temp WAV header before finalize.", nullptr, false, false);
            vTaskDelete(NULL);
            return;
        }

        size_t hdrFinalWritten = wavFile.write((const uint8_t*)&finalHeader, sizeof(WavHeader));
        wavFile.flush();
        size_t tempTotalSize = wavFile.size();
        wavFile.close();

        if (hdrFinalWritten != sizeof(WavHeader) || tempTotalSize != (sizeof(WavHeader) + totalPcmBytes)) {
            SD.remove(SD_TEMP_WAV_PATH);
            unlockSd();
            failRecording("Finalized WAV size mismatch on microSD; discarded incomplete file.", nullptr, false, false);
            vTaskDelete(NULL);
            return;
        }

        if (!SD.rename(SD_TEMP_WAV_PATH, _pendingFinalPath)) {
            SD.remove(SD_TEMP_WAV_PATH);
            unlockSd();
            failRecording("Failed to rename completed WAV into /recordings.", nullptr, false, false);
            vTaskDelete(NULL);
            return;
        }

        _totalBytes = SD.totalBytes();
        _usedBytes = SD.usedBytes();
        scanRecordingsLocked();
        unlockSd();

        setStatusLed(false);

        double actualDuration = (double)totalPcmBytes / (double)BYTES_PER_SECOND;
        double rms = (_samplesRecorded > 0) ? sqrt((double)sumSquares / (double)_samplesRecorded) : 0.0;

        _lastPublishedId = _pendingSessionId;
        _lastPublishedFilename = _pendingSessionId + ".WAV";
        _lastWavBytes = (uint32_t)tempTotalSize;
        _lastDurationSec = actualDuration;
        _fileOpenedAndCapturing = false;
        _mode = MODE_IDLE;
        _recTaskHandle = nullptr;

        Serial.printf("[REC] Saved & LED OFF: %s (%u B, %.2fs, peak=%d, rms=%.1f, wall=%ums)\n",
            _pendingFinalPath.c_str(), (unsigned int)tempTotalSize, actualDuration,
            (int)peakSample, rms, (unsigned int)elapsed);

        vTaskDelete(NULL);
    }

    SPIClass _sdSpi;
    I2SClass microphone;
    SemaphoreHandle_t _sdMutex = nullptr;
    SemaphoreHandle_t _startConfirmSem = nullptr;
    TaskHandle_t _recTaskHandle = nullptr;

    volatile RecorderMode _mode = MODE_IDLE;
    volatile bool _stopRequested = false;
    volatile bool _fileOpenedAndCapturing = false;
    volatile size_t _samplesRecorded = 0;
    size_t _targetSamples = 0;
    uint32_t _recStartMs = 0;

    bool _ledOn = false;
    bool _lastRawSwitchActive = false;
    bool _debouncedSwitchActive = false;
    bool _prevDebouncedSwitchActive = false;
    unsigned long _lastDebounceMs = 0;

    bool _sdMounted = false;
    bool _sdReadWriteOk = false;
    bool _micOk = false;
    String _cardTypeName = "NONE";
    String _sdError;
    String _micError;
    String _errorMessage;
    uint64_t _totalBytes = 0;
    uint64_t _usedBytes = 0;

    uint32_t _nextSeqNumber = 0;
    String _pendingSessionId;
    String _pendingFinalPath;
    String _lastPublishedId;
    String _lastPublishedFilename;
    uint32_t _lastWavBytes = 0;
    double _lastDurationSec = 0.0;

    std::vector<RecordingEntry> _recordings;
};
