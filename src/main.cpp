// ============================================================
// main.cpp
// Phiên bản ổn định: Sóng mượt, Auto-scale, Chống Lag
// ============================================================

#include <Wire.h>             
#include "MAX30105.h"         
#include <OneWire.h>          
#include <DallasTemperature.h> 
#include <Adafruit_GFX.h>     
#include <Adafruit_SSD1306.h> 
#include <Arduino.h>
#include "algorithm.h"       
#include "web_server.h"      
#include "gemini_service.h"  
#include <vector>            
#include <WiFi.h>            
#include <ESPmDNS.h>         
#include "soc/rtc_wdt.h"     

// --- CẤU HÌNH PIN ---
#define BUZZER_PIN 25      
#define LED_ALERT_PIN 26   
#define BUTTON_PIN 27      
#define DS18B20_PIN 18

// --- CẤU HÌNH THÔNG SỐ ---
#define FINGER_ON 30000    // Ngưỡng phát hiện ngón tay
#define IR_THRESHOLD 30000 
#define TIMETOBOOT 3000    // Thời gian chờ khởi động

// Cấu hình thời gian và ngưỡng
const uint32_t BUTTON_DEBOUNCE_MS = 20;
const uint32_t BUTTON_LONGPRESS_MS = 2000;
const float SPO2_ALERT_LOW = 94.0;
const float TEMP_ALERT_LOW = 35.0;
const float TEMP_ALERT_HIGH = 37.8;
const double BPM_ALERT_LOW = 50.0;
const double BPM_ALERT_HIGH = 120.0;
const uint32_t FINGER_GRACE_PERIOD_MS = 1000; // Thời gian chờ tay ổn định
const uint32_t ALGORITHM_STABILIZATION_MS = 6000; // Thời gian đợi thuật toán hội tụ

// --- WIFI INFO ---
const char* ssid = WIFI_SSID; 
const char* pass = WIFI_PASS;
const char* ap_ssid = "ESP32_SPO2_Monitor";
const char* ap_pass = "12345678";

SemaphoreHandle_t mux = NULL; // Mutex để khóa luồng

// --- BIẾN TRẠNG THÁI ---
volatile bool isPaused = false;    
volatile bool modeMeasure = false; // false: Đo nhiệt độ, true: Đo BPM/SpO2
volatile bool systemStarted = false; 
bool fingerDetected = false;       

// --- BIẾN DỮ LIỆU ---
double displayBPM = 0;       
float displaySpO2 = 0;       
float displayTempC = 0;      
volatile uint32_t latestRed = 0; 
volatile uint32_t latestIR = 0;  

double finalBPM = 0;
float finalSpO2 = 0;

unsigned long fingerStartTime = 0;
bool measurementReady = false; 

bool bpmAlert = false;
bool spo2Alert = false;
bool tempAlert = false;
bool overallAlertState = false; 
 
std::vector<double> ppgWaveformBuffer; // Buffer chứa sóng gửi lên Web

// --- CẤU HÌNH ĐỒ THỊ OLED ---
#define GRAPH_HEIGHT 26     
#define GRAPH_Y_POS 63      
#define GRAPH_TOP (GRAPH_Y_POS - GRAPH_HEIGHT)

int16_t graphBuffer[128];   // Buffer điểm ảnh đồ thị
float graphAvg = 0;         // Giá trị trung bình (DC)
float graphMin = -0.1;      
float graphMax = 0.1;       

// --- HÀNG ĐỢI ---
QueueHandle_t aiQueue = NULL;   // Queue cho AI Task
QueueHandle_t dataQueue = NULL; // Queue cho Processing Task
typedef struct {
    uint32_t red;
    uint32_t ir;
} PPGData;

// --- ĐỐI TƯỢNG PHẦN CỨNG ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
OneWire oneWire(DS18B20_PIN);
DallasTemperature tempSensor(&oneWire);
MAX30105 particleSensor;

// -------------------------------------------------------------------------
// HÀM VẼ ĐỒ THỊ TRÊN OLED (Auto-scale + Chống lag khi pause/no finger)
// -------------------------------------------------------------------------
void drawOLEDGraph(uint32_t rawValue, bool isPausedState, bool hasFinger) {
    // 1. ĐANG PAUSE -> ĐÓNG BĂNG HÌNH ẢNH
    if (isPausedState) {
        display.drawRect(0, GRAPH_TOP, 128, GRAPH_HEIGHT + 1, WHITE);
        for (int i = 0; i < 127; i++) {
            if (graphBuffer[i] > GRAPH_TOP && graphBuffer[i+1] > GRAPH_TOP) {
                 display.drawLine(i, graphBuffer[i], i + 1, graphBuffer[i+1], WHITE);
            }
        }
        return; 
    }

    // 2. KHÔNG CÓ TAY HOẶC TÍN HIỆU YẾU -> RESET ĐỒ THỊ
    if (!hasFinger || rawValue < 1000) {
        graphAvg = 0; 
        graphMin = -0.1; 
        graphMax = 0.1;
        for (int i = 0; i < 128; i++) graphBuffer[i] = GRAPH_Y_POS - (GRAPH_HEIGHT / 2);
        return; 
    }

    // 3. VẼ BÌNH THƯỜNG (Loại bỏ thành phần DC)
    float voltage = (rawValue / 262143.0) * 3.3;

    if (graphAvg == 0) graphAvg = voltage; 
    graphAvg = 0.9 * graphAvg + 0.1 * voltage; 
    float acSignal = (graphAvg - voltage); // Tín hiệu AC

    // Auto-scale (Tự động chỉnh biên độ)
    if (acSignal > graphMax) graphMax = acSignal;
    if (acSignal < graphMin) graphMin = acSignal;
    
    // Decay (Giảm dần biên độ Max/Min để không bị kẹt)
    graphMax *= 0.98; 
    graphMin *= 0.98;
    
    if (graphMax < 0.002) graphMax = 0.002;
    if (graphMin > -0.002) graphMin = -0.002;

    float range = graphMax - graphMin;
    int y = GRAPH_Y_POS - (GRAPH_HEIGHT / 2);
    
    // Map giá trị vào chiều cao màn hình
    if (range > 0) {
            y = GRAPH_Y_POS - (int)((acSignal - graphMin) / range * GRAPH_HEIGHT);
    }
    y = constrain(y, GRAPH_TOP + 1, GRAPH_Y_POS - 1);

    // Cuộn buffer sang trái và thêm điểm mới vào cuối
    for (int i = 0; i < 127; i++) graphBuffer[i] = graphBuffer[i+1];
    graphBuffer[127] = y;

    // Vẽ buffer ra màn hình
    display.drawRect(0, GRAPH_TOP, 128, GRAPH_HEIGHT + 1, WHITE);
    for (int i = 0; i < 127; i++) {
        if (graphBuffer[i] > GRAPH_TOP && graphBuffer[i+1] > GRAPH_TOP) {
                display.drawLine(i, graphBuffer[i], i + 1, graphBuffer[i+1], WHITE);
        }
    }
}

// -------------------------------------------------------------------------
// HÀM KẾT NỐI WIFI VÀ HIỂN THỊ OLED
// -------------------------------------------------------------------------
void connectToWiFiOrAP_OLED() {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(0, 10);
    display.print("Connecting WiFi...");
    display.display();
    Serial.println("Connecting to WiFi...");

    WiFi.mode(WIFI_STA); 
    delay(10); 
    WiFi.begin(ssid, pass); 
    unsigned long startAttemptTime = millis();

    // Vòng lặp chờ kết nối (timeout 10s)
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - startAttemptTime > 10000) break; 
        rtc_wdt_feed(); delay(500); 
    }

    display.clearDisplay();
    display.setTextSize(1);
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("\nWiFi connected!");
        Serial.println(WiFi.localIP());
        display.setCursor(0, 0); display.print("WIFI CONNECTED!");
        display.setCursor(0, 10); display.print(WiFi.localIP());
    } else {
        // Fallback sang AP Mode nếu không kết nối được
        Serial.println("\nStarting AP mode.");
        WiFi.mode(WIFI_AP);
        delay(10); WiFi.softAP(ap_ssid, ap_pass);
        display.setCursor(0, 0); display.print("AP MODE STARTED");
        display.setCursor(0, 10); display.print(WiFi.softAPIP());
    }
    display.setCursor(0, 25); display.print("http://esp32-monitor.local");
    display.setCursor(0, 45); display.print("Click to Start"); 
    display.display();
}

// -------------------------------------------------------------------------
// HÀM UPDATE MÀN HÌNH CHÍNH
// -------------------------------------------------------------------------
void updateOLED(float bpm, float spo2, float tempC, bool finger, bool paused, bool modeMeasure) {
    display.clearDisplay();
    display.setTextColor(WHITE);
    display.setTextSize(1);
    
    display.setCursor(0, 0); 
    display.print(modeMeasure ? "MAX" : "TEMP");
    
    if (paused) {
        display.setCursor(80, 0); 
        display.print("-PAUSE-");
    }
    
    if (!modeMeasure) {
        // Chế độ đo Nhiệt độ
        display.setTextSize(2);
        display.setCursor(0, 20);
        display.print("Temp:\n"); 
        display.print(" ");
        display.print(tempC, 2);
        display.setTextSize(1); display.print(" o");
        display.setTextSize(2); display.print("C");
    } else {
        // Chế độ đo SpO2/BPM
        if (finger) {
            unsigned long duration = millis() - fingerStartTime;
            if (duration < ALGORITHM_STABILIZATION_MS && !paused) {
                 // Đang đợi ổn định -> Vẽ thanh Loading
                 display.setCursor(0, 12); 
                 display.setTextSize(1); 
                 display.println("Dang do... giu yen");
                 int barWidth = map(duration, 0, ALGORITHM_STABILIZATION_MS, 0, 128);
                 display.drawRect(0, 22, 128, 6, WHITE); 
                 display.fillRect(0, 22, barWidth, 6, WHITE); 
                 drawOLEDGraph(latestRed, paused, true);
            } 
            else {
                 // Đã đo xong -> Hiện số liệu
                 measurementReady = true; 
                 display.setTextSize(1); display.setCursor(0, 10); display.print("BPM");
                 display.setTextSize(2); display.setCursor(24, 8); display.print((int)bpm); 
                 
                 display.setTextSize(1); display.setCursor(70, 10); display.print("SpO2");
                 display.setTextSize(2); display.setCursor(96, 8); display.print((int)spo2);
                 
                 if (!paused && (millis() / 500) % 2 == 0) {
                    display.fillCircle(62, 14, 2, WHITE);
                 }
                 drawOLEDGraph(latestRed, paused, true);
            }
        } else {
             // Không có ngón tay
             display.setTextSize(2); 
             display.setCursor(10, 20); 
             display.print("NO FINGER");
             if (measurementReady) { 
                 display.setTextSize(1); 
                 display.setCursor(15, 45); 
                 display.print("Last: "); 
                 display.print((int)finalBPM); 
                 display.print(" / "); 
                 display.print((int)finalSpO2);
             }
             drawOLEDGraph(0, false, false); 
        }
    }
    display.display(); 
}

// -------------------------------------------------------------------------
// TASK DISPLAY (Sửa lại bản gốc: 40ms/lần, gửi Web mỗi 200ms)
// -------------------------------------------------------------------------
void taskDisplay(void *pvParameters){
    (void) pvParameters;
    const uint32_t displayInterval = 40; 
    unsigned long lastPrintMs = 0;        
    
    static bool fingerStateAtPause = false; 
    static bool lastPausedState = false;    
    static bool prevFingerState_Display = false; 
    
    unsigned long tempRequestMs = 0;          
    const uint32_t TEMP_CONVERSION_TIME = 750; 
    bool tempRequested = false;                
    
    static unsigned long lastSerial = 0;

    for(;;){
        if (!systemStarted) { vTaskDelay(100 / portTICK_PERIOD_MS); continue; }

        // Lấy dữ liệu an toàn từ biến toàn cục (Mutex)
        xSemaphoreTake(mux, portMAX_DELAY);
        double bpm_local = displayBPM;
        float spo2_local = displaySpO2;
        float tempC_local = displayTempC;
        bool finger_local = fingerDetected;
        bool paused_local = isPaused;
        bool mode_local = modeMeasure;
        xSemaphoreGive(mux);
        
        // Logic chốt kết quả đo (Final Result)
        unsigned long duration = millis() - fingerStartTime;
        if (finger_local && !paused_local && duration >= ALGORITHM_STABILIZATION_MS) {
            xSemaphoreTake(mux, portMAX_DELAY);
            measurementReady = true;
            finalBPM = bpm_local;
            finalSpO2 = spo2_local;
            xSemaphoreGive(mux);
        }

        unsigned long now = millis();

        // Xử lý sự kiện rút tay/đặt tay
        if (finger_local && !prevFingerState_Display) {
            xSemaphoreTake(mux, portMAX_DELAY);
            displayBPM = 0; displaySpO2 = 0;
            finalBPM = 0; finalSpO2 = 0; 
            measurementReady = false; 
            bpmAlert = false; spo2Alert = false; overallAlertState = false; 
            ppgWaveformBuffer.clear(); 
            xSemaphoreGive(mux);
            bpm_local = 0; spo2_local = 0;
            
            updateOLED(bpm_local, spo2_local, tempC_local, finger_local, paused_local, mode_local);
            broadcastStatus(); 
            lastPrintMs = now; 
        }
        prevFingerState_Display = finger_local;
        
        // Cập nhật định kỳ 40ms
        if(now - lastPrintMs >= displayInterval && now > TIMETOBOOT){
            lastPrintMs = now;
            
            // Gửi dữ liệu Web/Serial mỗi 200ms
            if (now - lastSerial > 200) {
                 if (systemStarted) {
                    double s_bpm = finger_local ? bpm_local : finalBPM;
                    float s_spo2 = finger_local ? spo2_local : finalSpO2;
                    if (!finger_local && !measurementReady) { s_bpm = 0; s_spo2 = 0; }
                    Serial.printf("DATA:%.0f,%.0f,%.2f\n", s_bpm, s_spo2, tempC_local);
                 }
                 broadcastStatus(); 
                 lastSerial = now;
            }

            if(!mode_local){ 
                // Xử lý đo nhiệt độ (Non-blocking)
                lastPausedState = false; 
                if(!paused_local){
                    if (!tempRequested) {
                        tempSensor.requestTemperatures(); 
                        tempRequestMs = now; tempRequested = true;
                    } else if (now - tempRequestMs >= TEMP_CONVERSION_TIME) {
                        tempC_local = tempSensor.getTempCByIndex(0);
                        xSemaphoreTake(mux, portMAX_DELAY);
                        displayTempC = tempC_local; xSemaphoreGive(mux);
                        tempRequested = false; 
                    }
                }
                updateOLED(0, 0, tempC_local, false, paused_local, mode_local);
            } else { 
                tempRequested = false; 
                if(paused_local){
                    if (!lastPausedState) fingerStateAtPause = finger_local; 
                    updateOLED(bpm_local, spo2_local, 0, fingerStateAtPause, paused_local, mode_local);
                    lastPausedState = true;
                } else { 
                    lastPausedState = false;
                    updateOLED(bpm_local, spo2_local, 0, finger_local, paused_local, mode_local);
                }
            }

            // Logic cảnh báo (Alert)
            bool localBpmAlert = false;
            bool localSpo2Alert = false;
            bool localTempAlert = false;
            if(mode_local){ 
                if(finger_local && measurementReady) { 
                    if(bpm_local > 0 && (bpm_local < BPM_ALERT_LOW || bpm_local > BPM_ALERT_HIGH)) localBpmAlert = true;
                    if(spo2_local > 0 && spo2_local < SPO2_ALERT_LOW) localSpo2Alert = true;
                }
            } else { 
                if(tempC_local > 0 && (tempC_local < TEMP_ALERT_LOW || tempC_local > TEMP_ALERT_HIGH)) localTempAlert = true;
            }
            bool anyAlert = localBpmAlert || localSpo2Alert || localTempAlert;
            xSemaphoreTake(mux, portMAX_DELAY);
            bpmAlert = localBpmAlert; spo2Alert = localSpo2Alert; tempAlert = localTempAlert; overallAlertState = anyAlert; 
            xSemaphoreGive(mux);
            if(anyAlert) digitalWrite(LED_ALERT_PIN, HIGH); else digitalWrite(LED_ALERT_PIN, LOW);
        }
        vTaskDelay(10 / portTICK_PERIOD_MS); 
    }
}

// -------------------------------------------------------------------------
// CÁC TASK KHÁC
// -------------------------------------------------------------------------

// Task đọc cảm biến MAX30102
void taskMAX30102(void *pvParameters) {
    (void) pvParameters;
    PPGData sample; 
    bool prevFingerState = false; 
    for (;;) {
        if (!systemStarted) { vTaskDelay(100 / portTICK_PERIOD_MS); continue; }
        particleSensor.check();
        while (particleSensor.available()) {
            uint32_t r = particleSensor.getFIFORed();
            uint32_t i = particleSensor.getFIFOIR();
            // Kiểm tra ngón tay
            if (i < IR_THRESHOLD) { 
                if (prevFingerState) { 
                    xSemaphoreTake(mux, portMAX_DELAY);
                    fingerDetected = false; latestRed = 0; xSemaphoreGive(mux);
                    resetSignalBuffers(); 
                }
                prevFingerState = false; particleSensor.nextSample(); continue; 
            }
            if (!prevFingerState) { 
                xSemaphoreTake(mux, portMAX_DELAY);
                fingerDetected = true; fingerStartTime = millis(); xSemaphoreGive(mux);
                resetSignalBuffers(); 
            }
            prevFingerState = true; 
            xSemaphoreTake(mux, portMAX_DELAY);
            fingerDetected = true; latestRed = r; latestIR = i; xSemaphoreGive(mux);
            
            unsigned long now = millis();
            // Đẩy vào Queue để xử lý
            if (modeMeasure && !isPaused && (fingerStartTime > 0) && (now - fingerStartTime > FINGER_GRACE_PERIOD_MS)) {
                sample.red = r; sample.ir = i;
                xQueueSend(dataQueue, &sample, 0); 
            }
            particleSensor.nextSample(); 
        }
        vTaskDelay(2 / portTICK_PERIOD_MS);
    }
}

// Task xử lý thuật toán SpO2/BPM
void taskProcessing(void *pvParameters) {
    (void) pvParameters;
    PPGData sample;
    for (;;) {
        if (!systemStarted) { vTaskDelay(100 / portTICK_PERIOD_MS); continue; }
        if (xQueueReceive(dataQueue, &sample, portMAX_DELAY)) {
            double fred = (double)sample.red;
            double fir = (double)sample.ir;
            processSpO2(fred, fir); 
            processBPM(fred);       
            xSemaphoreTake(mux, portMAX_DELAY);
            displayBPM = constrain(beatsPerMinute, BPM_MIN, BPM_MAX);
            displaySpO2 = constrain(ESpO2, SPO2_MIN, SPO2_MAX);
            fingerDetected = true; 
            // Lưu dữ liệu vào buffer sóng để vẽ biểu đồ
            if(modeMeasure && !isPaused){
                double V_analog = (fred / 262143.0) * 3.3; 
                ppgWaveformBuffer.push_back(V_analog);
            }
            xSemaphoreGive(mux);
        }
    }
}

// Task xử lý nút bấm
void taskButton(void *pvParameters) {
    (void) pvParameters;
    pinMode(BUTTON_PIN, INPUT_PULLUP); pinMode(BUZZER_PIN, OUTPUT); pinMode(LED_ALERT_PIN, OUTPUT);
    const int buzzerChannel = 0; ledcSetup(buzzerChannel, 2000, 8); ledcAttachPin(BUZZER_PIN, buzzerChannel);
    bool lastState = digitalRead(BUTTON_PIN);
    unsigned long lastDebounceMs = 0; unsigned long pressStartMs = 0;     
    bool pressed = false; bool longPressTriggered = false; unsigned long lastClickTime = 0;    
    const unsigned long DOUBLE_CLICK_MS = 400; int clickCount = 0;                 
    for (;;) {
        bool currentState = digitalRead(BUTTON_PIN);
        if (currentState != lastState) lastDebounceMs = millis();
        if ((millis() - lastDebounceMs) > BUTTON_DEBOUNCE_MS) {
            if (currentState == LOW && !pressed) {
                pressed = true; pressStartMs = millis(); longPressTriggered = false;
            } else if (currentState == HIGH && pressed) {
                pressed = false; unsigned long now = millis();
                // Logic Double Click
                if (now - lastClickTime < DOUBLE_CLICK_MS) clickCount++; else clickCount = 1;
                lastClickTime = now;
                if (!longPressTriggered) {
                    if (clickCount == 1) {
                        if (!systemStarted) {
                            xSemaphoreTake(mux, portMAX_DELAY); systemStarted = true; modeMeasure = true; xSemaphoreGive(mux);
                            ledcWriteTone(buzzerChannel, 3000); vTaskDelay(150 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0);
                        } else {
                            // Pause/Resume
                            xSemaphoreTake(mux, portMAX_DELAY); isPaused = !isPaused; xSemaphoreGive(mux);
                            broadcastStatus(); 
                            ledcWriteTone(buzzerChannel, 2000); vTaskDelay(80 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0);
                        }
                    } else if (clickCount == 2) {
                        if (systemStarted) { 
                            // Đổi Mode
                            xSemaphoreTake(mux, portMAX_DELAY); modeMeasure = !modeMeasure; ppgWaveformBuffer.clear(); xSemaphoreGive(mux);
                            broadcastStatus(); 
                            ledcWriteTone(buzzerChannel, 2500); vTaskDelay(120 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0);
                            vTaskDelay(80 / portTICK_PERIOD_MS); ledcWriteTone(buzzerChannel, 2500);
                            vTaskDelay(120 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0);
                        }
                    }
                }
            }
            if (pressed && !longPressTriggered) {
                // Logic Long Press -> Restart
                if ((millis() - pressStartMs) >= BUTTON_LONGPRESS_MS) {
                    longPressTriggered = true; 
                    xSemaphoreTake(mux, portMAX_DELAY); systemStarted = false; xSemaphoreGive(mux);
                    display.clearDisplay(); display.setTextSize(2); display.setTextColor(WHITE);
                    display.setCursor(10, 25); display.print("RESTART !"); display.display(); 
                    ledcWriteTone(buzzerChannel, 3000); vTaskDelay(50 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0);
                    vTaskDelay(20 / portTICK_PERIOD_MS); ledcWriteTone(buzzerChannel, 3000);
                    vTaskDelay(50 / portTICK_PERIOD_MS); ledcWrite(buzzerChannel, 0); vTaskDelay(50 / portTICK_PERIOD_MS); 
                    ESP.restart();
                }
            }
        }
        lastState = currentState; vTaskDelay(10 / portTICK_PERIOD_MS);
    }
}

void setup() {
    Serial.begin(115200); delay(10); Serial.println(">> Booting..."); delay(500); 
    mux = xSemaphoreCreateMutex();
    aiQueue = xQueueCreate(5, sizeof(AIPrompt)); 
    Wire.begin(21, 22); 
    if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) { Serial.println("⛔ MAX30102 FAIL!"); while (1) vTaskDelay(1000/portTICK_PERIOD_MS); }
    const uint8_t MAX_LED_BRIGHTNESS = 0x7F; const uint8_t MAX_SAMPLE_AVERAGE = 4; const uint8_t MAX_LED_MODE = 2;          
    const uint16_t MAX_SAMPLE_RATE = 200; const uint16_t MAX_PULSE_WIDTH = 411; const uint16_t MAX_ADC_RANGE = 16384;    
    particleSensor.setup(MAX_LED_BRIGHTNESS, MAX_SAMPLE_AVERAGE, MAX_LED_MODE, MAX_SAMPLE_RATE, MAX_PULSE_WIDTH, MAX_ADC_RANGE);
    particleSensor.enableDIETEMPRDY();
    tempSensor.begin(); delay(200);
    if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) { if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) { Serial.println("⛔ OLED FAIL!"); while (1) vTaskDelay(1000/portTICK_PERIOD_MS); }}
    display.clearDisplay(); display.setTextSize(2); display.setTextColor(WHITE);
    display.setCursor(10, 25); display.print("Booting..."); display.display();
    connectToWiFiOrAP_OLED(); setupWebServer();
    const char* mdns_hostname = "esp32-monitor"; 
    if (!MDNS.begin(mdns_hostname)) Serial.println("MDNS Error!"); else MDNS.addService("http", "tcp", 80); 
    dataQueue = xQueueCreate(64, sizeof(PPGData)); 
    // Tạo Tasks và gán Core
    xTaskCreatePinnedToCore(taskMAX30102, "PPGRead", 2*1024, NULL, 2, NULL, 1);
    xTaskCreatePinnedToCore(taskDisplay, "Display", 6*1024, NULL, 2, NULL, 1); 
    xTaskCreatePinnedToCore(taskProcessing, "Processing", 8*1024, NULL, 1, NULL, 1); 
    xTaskCreatePinnedToCore(taskButton, "Button", 2*1024, NULL, 1, NULL, 1); 
    xTaskCreatePinnedToCore(taskAIProcessor, "AI Task", 10240, NULL, 1, NULL, 1); 
}

void loop() { vTaskDelay(1000 / portTICK_PERIOD_MS); }