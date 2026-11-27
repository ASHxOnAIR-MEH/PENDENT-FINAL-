/**
 * ============================================================================
 * Ambient Memory Pendant — ESP32-S3 Super Mini + INMP441 + SPI MicroSD
 * ============================================================================
 * Target:      ESP32-S3 Super Mini (native USB CDC, 4MB+ QIO Flash)
 * Microphone:  INMP441 I2S Digital MEMS (BCLK=GPIO2, WS=GPIO4, SD=GPIO5, L/R=GND)
 * Storage:     Blue 3.3V SPI MicroSD reader (SCK=GPIO7, MISO=GPIO8, MOSI=GPIO9, CS=GPIO10)
 * Controls:    Status LED (PIN_STATUS_LED=GPIO1), Stop Switch (PIN_STOP_SWITCH=GPIO6 -> GND)
 * Audio Spec:  16,000 Hz, 16-bit Signed Mono PCM RIFF/WAVE
 * Network:     Wi-Fi SoftAP "AmbientPendant-WiFi" (pwd: "pendant123") -> http://192.168.4.1/
 * ============================================================================
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>

#include "config.h"
#include "wav_header.h"
#include "audio_storage.h"

WebServer httpServer(WIFI_HTTP_PORT);

static String formatBytesHuman(uint64_t bytes) {
    if (bytes >= (1024ULL * 1024ULL * 1024ULL)) {
        return String((double)bytes / (1024.0 * 1024.0 * 1024.0), 2) + " GB";
    }
    if (bytes >= (1024ULL * 1024ULL)) {
        return String((double)bytes / (1024.0 * 1024.0), 1) + " MB";
    }
    return String((unsigned long)(bytes / 1024ULL)) + " KB";
}

static String extractLastSegment(const String& uri) {
    int lastSlash = uri.lastIndexOf('/');
    String name = (lastSlash >= 0) ? uri.substring(lastSlash + 1) : uri;
    int qPos = name.indexOf('?');
    if (qPos >= 0) name = name.substring(0, qPos);
    return name;
}

static void sendCorsOptions() {
    httpServer.send(204);
}

// ─── Local Fallback Web UI (http://192.168.4.1/) ────────────────────────────
static void handleRootPage() {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    std::vector<RecordingEntry> list = mgr.listRecordings();

    String html;
    html.reserve(7200);

    html += F(
        "<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"UTF-8\">"
        "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1.0\">"
        "<title>Ambient Memory Pendant</title>"
        "<style>"
        ":root{--bg:#FAF7F2;--card:#FFFDFA;--sand:#F1EBE1;--ink:#231F1D;--muted:#685E54;--brass:#8B7048;--green:#4D6B3C;--red:#B54A35;--line:#E2D8C8;}"
        "*{box-sizing:border-box;margin:0;padding:0;font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;}"
        "body{background:var(--bg);color:var(--ink);padding:18px 16px 40px;display:flex;justify-content:center;}"
        ".wrap{max-width:560px;width:100%;display:flex;flex-direction:column;gap:16px;}"
        "h1,h2{font-family:Georgia,serif;font-weight:600;}"
        ".card{background:var(--card);border:1px solid var(--line);border-radius:18px;padding:20px;}"
        ".pill{display:inline-block;padding:5px 12px;border-radius:999px;font-size:12px;font-weight:700;}"
        ".ok{background:#EAF2E6;color:var(--green);}.rec{background:#FDECE8;color:var(--red);}.err{background:#FDECE8;color:var(--red);}"
        ".row{display:flex;justify-content:space-between;padding:8px 0;font-size:14px;border-bottom:1px solid #EFE8DC;gap:12px;}"
        ".row:last-child{border-bottom:none;}.lbl{color:var(--muted);}"
        ".btn{width:100%;min-height:48px;padding:13px 18px;border-radius:999px;border:1px solid transparent;font-size:16px;font-weight:600;cursor:pointer;text-align:center;text-decoration:none;display:inline-flex;align-items:center;justify-content:center;}"
        ".btn-dark{background:var(--ink);color:#FAF7F2;}"
        ".btn-out{background:transparent;border-color:#C9BCA8;color:var(--ink);}"
        ".btn:disabled{opacity:.45;cursor:not-allowed;}"
        ".notice{background:var(--sand);border-left:3px solid var(--brass);padding:12px 14px;border-radius:10px;font-size:14px;line-height:1.45;color:var(--ink);}"
        ".rec-item{background:var(--sand);border-radius:14px;padding:14px;margin-top:10px;}"
        "audio{width:100%;margin:10px 0 8px;height:40px;}"
        ".mono{font-family:ui-monospace,monospace;font-size:13px;color:var(--muted);}"
        "</style></head><body><div class=\"wrap\">"
    );

    html += F("<div class=\"card\"><div style=\"display:flex;justify-content:space-between;align-items:center;gap:8px;\">"
              "<div><div style=\"font-size:11px;letter-spacing:.12em;color:var(--brass);text-transform:uppercase;\">Pendant Local Page</div>"
              "<h1 style=\"font-size:26px;margin-top:2px;\">Ambient Pendant</h1></div>");
    if (mgr.isFileOpenedAndCapturing()) {
        html += F("<span id=\"badge\" class=\"pill rec\">RECORDING</span>");
    } else if (!mgr.isSdMounted() || !mgr.isSdReadWriteOk() || !mgr.isMicOk()) {
        html += F("<span id=\"badge\" class=\"pill err\">SD / MIC ISSUE</span>");
    } else {
        html += F("<span id=\"badge\" class=\"pill ok\">CONNECTED</span>");
    }
    html += F("</div>");

    html += F("<div class=\"notice\" style=\"margin-top:14px;\">"
              "<strong>Hotspot Notice:</strong> <code>AmbientPendant-WiFi</code> has no internet. "
              "Record and download WAV files here, then switch back to normal Wi-Fi or mobile data to import them into the PWA and run Gemini."
              "</div>");

    if (!mgr.isSdMounted() || !mgr.isSdReadWriteOk()) {
        html += "<div class=\"notice\" style=\"margin-top:10px;border-left-color:var(--red);background:#FDECE8;\"><strong>microSD Problem:</strong> " + mgr.sdError() + "</div>";
    }
    if (!mgr.isMicOk()) {
        html += "<div class=\"notice\" style=\"margin-top:10px;border-left-color:var(--red);background:#FDECE8;\"><strong>Microphone Problem:</strong> " + mgr.micError() + "</div>";
    }
    if (mgr.errorMessage().length() > 0) {
        html += "<div class=\"notice\" style=\"margin-top:10px;border-left-color:var(--red);background:#FDECE8;\"><strong>Recording Error:</strong> " + mgr.errorMessage() + "</div>";
    }
    if (mgr.lastPublishedFilename().length() > 0 && !mgr.isRecording()) {
        html += "<div class=\"notice\" style=\"margin-top:10px;border-left-color:var(--green);background:#EAF2E6;\"><strong>Recording saved:</strong> " + mgr.lastPublishedFilename() + " (" + String(mgr.lastDurationSec(), 1) + "s)</div>";
    }

    html += "<div style=\"margin-top:12px;\">";
    html += "<div class=\"row\"><span class=\"lbl\">microSD Storage</span><span>" + (mgr.isSdMounted() && mgr.isSdReadWriteOk() ? (formatBytesHuman(mgr.freeBytes()) + " free / " + formatBytesHuman(mgr.totalBytes())) : "Unavailable") + "</span></div>";
    html += "<div class=\"row\"><span class=\"lbl\">LED &amp; Stop Switch</span><span>LED GPIO" + String(PIN_STATUS_LED) + (mgr.isLedOn() ? " (ON)" : " (OFF)") + " &bull; Stop GPIO" + String(PIN_STOP_SWITCH) + "</span></div>";
    html += "<div class=\"row\"><span class=\"lbl\">Recording Timer</span><span id=\"progTxt\" class=\"mono\">" + String(mgr.elapsedMs() / 1000) + "s</span></div>";
    html += F("</div>");

    html += F("<div style=\"display:grid;gap:10px;margin-top:16px;\">");
    bool busy = mgr.isRecording() || !mgr.isSdReadWriteOk() || !mgr.isMicOk();
    html += "<button id=\"btnStart\" class=\"btn btn-dark\" onclick=\"startRec()\"" + String(busy ? " disabled" : "") + ">Start recording</button>";
    html += "<div id=\"stopHint\" class=\"notice\" style=\"display:" + String(mgr.isFileOpenedAndCapturing() ? "block" : "none") + ";\">"
            "<strong>Press the pendant&rsquo;s stop switch</strong> on GPIO " + String(PIN_STOP_SWITCH) + " to finish saving. You can close this page while recording continues."
            "</div>";
    html += "<button class=\"btn btn-out\" style=\"min-height:42px;font-size:14px;\" onclick=\"remountSd()\"" + String(mgr.isRecording() ? " disabled" : "") + ">Check microSD card again</button>";
    html += F("</div></div>");

    // Completed Recordings Card
    html += "<div class=\"card\"><div style=\"display:flex;justify-content:space-between;align-items:center;\">"
            "<h2 style=\"font-size:21px;\">Recordings (" + String((unsigned int)list.size()) + ")</h2>"
            "<button class=\"btn btn-out\" style=\"width:auto;min-height:38px;padding:6px 14px;font-size:13px;\" onclick=\"location.reload()\">Refresh</button></div>";

    if (list.empty()) {
        html += F("<p style=\"color:var(--muted);font-size:14px;margin-top:12px;\">No completed recordings on microSD yet.</p>");
    } else {
        for (int i = (int)list.size() - 1; i >= 0; i--) {
            const auto& r = list[i];
            html += "<div class=\"rec-item\">";
            html += "<div style=\"display:flex;justify-content:space-between;align-items:baseline;gap:8px;\">";
            html += "<strong>" + r.filename + "</strong>";
            html += "<span class=\"mono\">" + String(r.durationSeconds, 1) + "s &bull; " + formatBytesHuman(r.fileSizeBytes) + "</span></div>";
            html += "<audio controls preload=\"none\" src=\"/api/recordings/" + r.id + "?play=1\"></audio>";
            html += "<a class=\"btn btn-dark\" style=\"min-height:42px;font-size:14px;\" href=\"/api/recordings/" + r.id + "\" download=\"" + r.filename + "\">Download WAV</a>";
            html += "</div>";
        }
    }
    html += F("</div>");

    html += F(
        "<script>"
        "let t=null;"
        "function startRec(){fetch('/api/record/start',{method:'POST'}).then(r=>r.json()).then(d=>{"
        "if(d.error){alert(d.error);return;}"
        "if(d.fileOpened){document.getElementById('stopHint').style.display='block';startPoll();}"
        "}).catch(e=>alert(e));}"
        "function remountSd(){fetch('/api/storage/remount',{method:'POST'}).then(r=>r.json()).then(d=>{if(!d.success&&d.message)alert(d.message);location.reload();});}"
        "function startPoll(){"
        "document.getElementById('btnStart').disabled=true;"
        "if(t)clearInterval(t);t=setInterval(()=>fetch('/status').then(r=>r.json()).then(d=>{"
        "document.getElementById('progTxt').innerText=(d.elapsedSec||0)+'s';"
        "if(!d.isRecording){clearInterval(t);setTimeout(()=>location.reload(),600);}"
        "}).catch(()=>{}),700);}"
        "if(document.getElementById('badge').innerText==='RECORDING')startPoll();"
        "</script></div></body></html>"
    );

    httpServer.send(200, "text/html", html);
}

// ─── Genuine Status JSON ──────────────────────────────────────────────────────
static void handleStatusJson() {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    DynamicJsonDocument doc(1024);

    doc["deviceId"] = PENDANT_DEVICE_ID;
    doc["hardwareRevision"] = DEVICE_HARDWARE_NAME;
    doc["firmwareVersion"] = FIRMWARE_VERSION;
    doc["apSsid"] = WIFI_AP_SSID;
    doc["apUrl"] = "http://" + WiFi.softAPIP().toString();
    doc["connectionState"] = "connected";
    doc["isRecording"] = mgr.isRecording();
    doc["fileOpened"] = mgr.isFileOpenedAndCapturing();
    doc["elapsedSec"] = mgr.elapsedMs() / 1000;
    doc["samplesRecorded"] = mgr.samplesRecorded();
    doc["totalSamples"] = mgr.targetSamples();

    doc["ledPin"] = PIN_STATUS_LED;
    doc["ledActiveHigh"] = (STATUS_LED_ACTIVE_HIGH != 0);
    doc["ledOn"] = mgr.isLedOn();
    doc["switchPin"] = PIN_STOP_SWITCH;
    doc["switchActiveLow"] = (STOP_SWITCH_ACTIVE_LOW != 0);

    doc["micOk"] = mgr.isMicOk();
    doc["micError"] = mgr.micError();
    doc["errorMessage"] = mgr.errorMessage();

    JsonObject sd = doc.createNestedObject("sd");
    sd["mounted"] = mgr.isSdMounted();
    sd["readWriteOk"] = mgr.isSdReadWriteOk();
    sd["cardType"] = mgr.cardTypeName();
    sd["totalBytes"] = mgr.totalBytes();
    sd["usedBytes"] = mgr.usedBytes();
    sd["freeBytes"] = mgr.freeBytes();
    sd["status"] = mgr.isSdMounted() ? (mgr.isSdReadWriteOk() ? "mounted" : "write_error") : "missing";
    sd["error"] = mgr.sdError();

    if (mgr.lastPublishedId().length() > 0) {
        JsonObject last = doc.createNestedObject("lastSavedRecording");
        last["id"] = mgr.lastPublishedId();
        last["filename"] = mgr.lastPublishedFilename();
        last["fileSizeBytes"] = mgr.lastWavBytes();
        last["durationSeconds"] = mgr.lastDurationSec();
    } else {
        doc["lastSavedRecording"] = nullptr;
    }

    String out;
    serializeJson(doc, out);
    httpServer.send(200, "application/json", out);
}

static void handleRecordingsJson() {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    std::vector<RecordingEntry> list = mgr.listRecordings();

    DynamicJsonDocument doc(8192);
    JsonArray arr = doc.to<JsonArray>();
    for (int i = (int)list.size() - 1; i >= 0; i--) {
        const auto& r = list[i];
        JsonObject obj = arr.createNestedObject();
        obj["id"] = r.id;
        obj["sessionId"] = r.id;
        obj["deviceId"] = PENDANT_DEVICE_ID;
        obj["filename"] = r.filename;
        obj["fileSizeBytes"] = r.fileSizeBytes;
        obj["durationSeconds"] = r.durationSeconds;
        obj["sampleRateHz"] = AUDIO_SAMPLE_RATE;
        obj["channels"] = AUDIO_CHANNELS;
        obj["bitsPerSample"] = AUDIO_BITS_PER_SAMPLE;
        obj["downloadUrl"] = "/api/recordings/" + r.id;
    }

    String out;
    serializeJson(doc, out);
    httpServer.send(200, "application/json", out);
}

static void triggerRecordHttp(size_t targetSamples) {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    String err, sid;
    if (!mgr.startRecording(targetSamples, err, sid)) {
        DynamicJsonDocument doc(256);
        doc["success"] = false;
        doc["fileOpened"] = false;
        doc["error"] = err;
        String out;
        serializeJson(doc, out);
        httpServer.send(409, "application/json", out);
        return;
    }
    DynamicJsonDocument doc(256);
    doc["success"] = true;
    doc["status"] = "recording";
    doc["fileOpened"] = true;
    doc["ledOn"] = mgr.isLedOn();
    doc["sessionId"] = sid;
    String out;
    serializeJson(doc, out);
    httpServer.send(200, "application/json", out);
}

static void streamSdWavByIdOrFilename(const String& token) {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    if (token.indexOf("..") >= 0 || token.indexOf('/') >= 0 || token.length() == 0) {
        httpServer.send(400, "text/plain", "Invalid recording ID");
        return;
    }
    if (!mgr.isSdMounted()) {
        httpServer.send(503, "text/plain", "MicroSD not mounted");
        return;
    }
    if (mgr.isRecording()) {
        httpServer.send(409, "text/plain", "Cannot download while recording is active. Press stop switch first.");
        return;
    }

    if (!mgr.lockSd(pdMS_TO_TICKS(3000))) {
        httpServer.send(503, "text/plain", "Storage busy");
        return;
    }

    String fname, path;
    if (!mgr.resolveRecordingPath(token, fname, path)) {
        mgr.unlockSd();
        httpServer.send(404, "text/plain", "WAV file not found");
        return;
    }

    File file = SD.open(path, FILE_READ);
    if (!file) {
        mgr.unlockSd();
        httpServer.send(500, "text/plain", "Failed to open WAV on microSD");
        return;
    }

    bool inlinePlay = httpServer.arg("play") == "1";
    httpServer.sendHeader("Content-Disposition",
        String(inlinePlay ? "inline" : "attachment") + "; filename=\"" + fname + "\"");
    httpServer.sendHeader("Accept-Ranges", "none");
    httpServer.sendHeader("Cache-Control", "no-store");

    size_t sent = httpServer.streamFile(file, "audio/wav");
    file.close();
    mgr.unlockSd();

    Serial.printf("[HTTP] Streamed %s (%u bytes)\n", path.c_str(), (unsigned int)sent);
}

// ─── Setup & Loop ─────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    unsigned long waitStart = millis();
    while (!Serial && (millis() - waitStart < 2000)) {
        delay(10);
    }

    Serial.println("\n========================================================");
    Serial.println(" Ambient Memory Pendant — ESP32-S3 Super Mini + microSD ");
    Serial.println("========================================================");
    Serial.printf ("INMP441 I2S : BCLK=GPIO%d, WS=GPIO%d, SD=GPIO%d, L/R=GND\n", PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DIN);
    Serial.printf ("SPI microSD : SCK=GPIO%d, MISO=GPIO%d, MOSI=GPIO%d, CS=GPIO%d\n", PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);

    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    mgr.initControls();
    mgr.initStorage();
    mgr.initI2S();

    WiFi.mode(WIFI_AP);
    if (WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS)) {
        Serial.printf("[WiFi] SoftAP SSID: %s | Password: %s\n", WIFI_AP_SSID, WIFI_AP_PASS);
        Serial.printf("[WiFi] Local URL:   http://%s/\n", WiFi.softAPIP().toString().c_str());
    } else {
        Serial.println("[WiFi] ERROR: Failed to start SoftAP.");
    }

    httpServer.enableCORS(true);
    httpServer.on("/", HTTP_GET, handleRootPage);
    httpServer.on("/status", HTTP_GET, handleStatusJson);
    httpServer.on("/api/status", HTTP_GET, handleStatusJson);
    httpServer.on("/api/telemetry", HTTP_GET, handleStatusJson);
    httpServer.on("/api/recordings", HTTP_GET, handleRecordingsJson);
    httpServer.on("/api/manifest", HTTP_GET, handleRecordingsJson);

    httpServer.on("/api/record/start", HTTP_POST, []() { triggerRecordHttp(MAX_RECORDING_SAMPLES); });
    httpServer.on("/api/record/test10", HTTP_POST, []() { triggerRecordHttp(TEST_TARGET_SAMPLES); });
    httpServer.on("/api/record/stop", HTTP_POST, []() {
        bool ok = PendantAudioSdManager::instance().requestStop();
        httpServer.send(ok ? 200 : 409, "application/json", ok ? "{\"success\":true,\"stopping\":true}" : "{\"success\":false,\"error\":\"Not recording\"}");
    });

    httpServer.on("/api/storage/remount", HTTP_POST, []() {
        PendantAudioSdManager& m = PendantAudioSdManager::instance();
        bool ok = m.initStorage();
        DynamicJsonDocument d(256);
        d["success"] = ok;
        d["message"] = ok ? "microSD mounted and writable." : m.sdError();
        String out; serializeJson(d, out);
        httpServer.send(ok ? 200 : 500, "application/json", out);
    });

    httpServer.onNotFound([]() {
        if (httpServer.method() == HTTP_OPTIONS) {
            sendCorsOptions();
            return;
        }
        String uri = httpServer.uri();
        if (uri.startsWith("/recordings/")) {
            streamSdWavByIdOrFilename(extractLastSegment(uri));
            return;
        }
        if (uri.startsWith("/api/recordings/")) {
            String rest = uri.substring(strlen("/api/recordings/"));
            int slashPos = rest.indexOf('/');
            String recId = (slashPos >= 0) ? rest.substring(0, slashPos) : rest;
            streamSdWavByIdOrFilename(recId);
            return;
        }
        httpServer.send(404, "application/json", "{\"error\":\"NOT_FOUND\"}");
    });

    httpServer.begin();
    Serial.println("[HTTP] Server ready. Serial cmds: status | miccheck | remount | list | start | record10 | stop");
    Serial.println("========================================================\n");
}

void loop() {
    PendantAudioSdManager& mgr = PendantAudioSdManager::instance();
    mgr.pollPhysicalStopSwitch();
    httpServer.handleClient();

    if (Serial.available()) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        if (cmd.equalsIgnoreCase("status")) {
            Serial.printf("[STATUS] Mic=%s | SD=%s (%s, Free=%s) | Recording=%s | LED=%s\n",
                mgr.isMicOk() ? "OK" : "ERR",
                mgr.isSdReadWriteOk() ? "OK" : "ERR",
                mgr.cardTypeName().c_str(),
                formatBytesHuman(mgr.freeBytes()).c_str(),
                mgr.isRecording() ? "YES" : "NO",
                mgr.isLedOn() ? "ON" : "OFF");
        } else if (cmd.equalsIgnoreCase("miccheck")) {
            mgr.logMicDiagnosticSample();
        } else if (cmd.equalsIgnoreCase("remount")) {
            mgr.initStorage();
        } else if (cmd.equalsIgnoreCase("list")) {
            auto recs = mgr.listRecordings();
            Serial.printf("[SD] %u completed WAV(s):\n", (unsigned int)recs.size());
            for (const auto& r : recs) {
                Serial.printf("  - [%s] %s (%u bytes, %.2fs)\n", r.id.c_str(), r.filename.c_str(), (unsigned int)r.fileSizeBytes, r.durationSeconds);
            }
        } else if (cmd.equalsIgnoreCase("start")) {
            String err, sid;
            if (mgr.startRecording(MAX_RECORDING_SAMPLES, err, sid)) {
                Serial.println("[CMD] Started continuous recording (press stop switch on GPIO" + String(PIN_STOP_SWITCH) + "): " + sid);
            } else {
                Serial.println("[CMD] Start rejected: " + err);
            }
        } else if (cmd.equalsIgnoreCase("record10")) {
            String err, sid;
            if (mgr.startRecording(TEST_TARGET_SAMPLES, err, sid)) {
                Serial.println("[CMD] Started 10s test recording: " + sid);
            } else {
                Serial.println("[CMD] Record rejected: " + err);
            }
        } else if (cmd.equalsIgnoreCase("stop")) {
            mgr.requestStop();
        }
    }
    delay(2);
}
