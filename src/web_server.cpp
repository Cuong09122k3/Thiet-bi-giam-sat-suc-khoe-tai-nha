// ============================================================
// web_server.cpp
// Đồng bộ 100% logic hiển thị
// ============================================================

#include "web_server.h" 
#include "gemini_service.h" 
#include <WiFi.h>
#include <AsyncTCP.h>          
#include <ESPAsyncWebServer.h> 
#include <ESPmDNS.h>
#include <vector> 
#include <SPIFFS.h>            
#include <ArduinoJson.h>       

#define WEB_STABILIZATION_MS 6000

AsyncWebServer server(80);     
AsyncWebSocket ws("/ws");      

// Callback xử lý sự kiện WebSocket
void onWsEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data, size_t len) {
    if (type == WS_EVT_CONNECT) {
        Serial.printf("WS Client connected: %u\n", client->id());
    } else if (type == WS_EVT_DISCONNECT) {
        Serial.printf("WS Client disconnected: %u\n", client->id());
    } else if (type == WS_EVT_DATA) {
        AwsFrameInfo *info = (AwsFrameInfo*)arg;
        if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT) {
            data[len] = 0; 
            String msg = (char*)data;
            // Xử lý các lệnh từ Client
            if (msg == "PAUSE") {
                xSemaphoreTake(mux, portMAX_DELAY); isPaused = !isPaused; xSemaphoreGive(mux);
            } else if (msg == "MODE") {
                xSemaphoreTake(mux, portMAX_DELAY); modeMeasure = !modeMeasure; ppgWaveformBuffer.clear(); xSemaphoreGive(mux);
            } else if (msg == "RESTART") {
                ESP.restart();
            } else if (msg == "AI_DIAGNOSE") {
                // Lấy dữ liệu hiện tại để tạo prompt
                xSemaphoreTake(mux, portMAX_DELAY);
                double bpm_val = (measurementReady) ? finalBPM : displayBPM;
                float spo2_val = (measurementReady) ? finalSpO2 : displaySpO2;
                float tempC_local = displayTempC; bool mode_local = modeMeasure;
                xSemaphoreGive(mux);
                String prompt = "";
                if (mode_local) prompt = "Chỉ số: Tim " + String(bpm_val, 0) + " bpm, SpO2 " + String(spo2_val, 0) + "%.";
                else prompt = "Chỉ số: Nhiệt độ " + String(tempC_local, 2) + " độ C.";
                // Gửi vào Queue AI
                if (aiQueue != NULL) {
                    AIPrompt aiRequest; strncpy(aiRequest.prompt, prompt.c_str(), sizeof(aiRequest.prompt) - 1);
                    aiRequest.prompt[sizeof(aiRequest.prompt) - 1] = '\0'; xQueueSend(aiQueue, &aiRequest, pdMS_TO_TICKS(10));
                }
            } else if (msg.startsWith("AI_QUERY:")) {
                String query = msg.substring(10); 
                if (aiQueue != NULL) {
                    AIPrompt aiRequest; strncpy(aiRequest.prompt, query.c_str(), sizeof(aiRequest.prompt) - 1);
                    aiRequest.prompt[sizeof(aiRequest.prompt) - 1] = '\0'; xQueueSend(aiQueue, &aiRequest, pdMS_TO_TICKS(10));
                }
            }
        }
    }
}

// Hàm gửi dữ liệu đến tất cả Client
void broadcastStatus() {
    if (ws.count() == 0) return;

    xSemaphoreTake(mux, portMAX_DELAY);
    double bpm_local = displayBPM;
    float spo2_local = displaySpO2;
    double final_bpm_local = finalBPM; 
    float final_spo2_local = finalSpO2;
    float tempC = displayTempC;
    bool finger_local = fingerDetected;
    bool paused_local = isPaused;
    bool mode_local = modeMeasure;
    bool bpm_alert = bpmAlert; bool spo2_alert = spo2Alert; bool temp_alert = tempAlert; bool overall_alert = overallAlertState; 
    bool ready_local = measurementReady; 
    unsigned long start_time_local = fingerStartTime; 
    
    // Copy buffer sóng để gửi
    std::vector<double> waveform_local;
    if (mode_local && !paused_local && finger_local) {
         waveform_local = ppgWaveformBuffer; ppgWaveformBuffer.clear();
    }
    xSemaphoreGive(mux);

    String statusStr = "NO FINGER";
    String bpmStr = "--";
    String spo2Str = "--";

    if (mode_local) { 
        if (finger_local) {
            if (paused_local) statusStr = "PAUSED"; else statusStr = "RUNNING";
            
            unsigned long duration = millis() - start_time_local;

            if (duration < WEB_STABILIZATION_MS && !paused_local) {
                int percent = (duration * 100) / WEB_STABILIZATION_MS;
                if (percent > 99) percent = 99;
                bpmStr = "Measuring..."; 
                spo2Str = String(percent) + "%"; 
            } 
            else {
                bpmStr = String(bpm_local, 0); 
                spo2Str = String(spo2_local, 0);
            }

        } else {
            statusStr = "NO FINGER";
            // CHÍNH XÁC LOGIC OLE: Rút tay thì dùng biến Final (Chốt)
            if (ready_local) {
                bpmStr = String(final_bpm_local, 0); 
                spo2Str = String(final_spo2_local, 0);
            } else {
                bpmStr = "--"; spo2Str = "--";
            }
        }
    } else { 
        if (paused_local) statusStr = "PAUSED"; else statusStr = "RUNNING";
    }

    // Đóng gói JSON
    static DynamicJsonDocument jsonDoc(2048); jsonDoc.clear();
    jsonDoc["bpm"] = bpmStr; 
    jsonDoc["spo2"] = spo2Str;
    jsonDoc["temp"] = String(tempC, 2);
    jsonDoc["mode"] = mode_local ? "MAX" : "TEMP";
    jsonDoc["status"] = statusStr;
    
    // Cảnh báo chỉ hiện khi có tay và đo xong
    if (mode_local && finger_local && !ready_local) {
        jsonDoc["bpm_alert"] = false;
        jsonDoc["spo2_alert"] = false;
        jsonDoc["overall_alert"] = false;
    } else {
        jsonDoc["bpm_alert"] = bpm_alert; 
        jsonDoc["spo2_alert"] = spo2_alert; 
        jsonDoc["overall_alert"] = overall_alert;
    }
    jsonDoc["temp_alert"] = temp_alert; 

    JsonArray ppgWave = jsonDoc.createNestedArray("ppg_wave");
    for (double val : waveform_local) ppgWave.add(val); 

    String jsonString; serializeJson(jsonDoc, jsonString); ws.textAll(jsonString); 
}

void setupWebServer() {
    if(!SPIFFS.begin(true)){ Serial.println("⛔ Error mounting SPIFFS"); return; }
    ws.onEvent(onWsEvent); server.addHandler(&ws); 
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(SPIFFS, "/index.html", "text/html"); });
    server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(SPIFFS, "/style.css", "text/css"); });
    server.on("/app.js", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(SPIFFS, "/app.js", "text/javascript"); });
    server.on("/chart.js", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(SPIFFS, "/chart.js", "text/javascript"); });
    server.on("/logo.png", HTTP_GET, [](AsyncWebServerRequest *request){ request->send(SPIFFS, "/logo.png", "image/png"); });
    server.begin(); 
}

// Task xử lý AI riêng biệt
void taskAIProcessor(void *pvParameters) {
    Serial.println("AI Task: Started.");
    AIPrompt promptToProcess; String prompt; 
    for (;;) {
        if (xQueueReceive(aiQueue, &promptToProcess, portMAX_DELAY)) {
            prompt = String(promptToProcess.prompt);
            const int MAX_AI_RETRIES = 10; String answer = ""; 
            // Thử lại nếu lỗi
            for (int i = 0; i < MAX_AI_RETRIES; i++) {
                answer = callGemini(prompt); 
                if (!answer.startsWith("Lỗi:")) break; 
                if (i < MAX_AI_RETRIES - 1) vTaskDelay(500 / portTICK_PERIOD_MS); 
            }
            if (ws.count() > 0) {
                if (answer.startsWith("Lỗi:")) ws.textAll("AI_ERROR:" + answer); else ws.textAll("AI_RESPONSE:" + answer);
            }
        }
    }
}