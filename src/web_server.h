// ============================================================
// web_server.h
// Tệp Header: Đã thêm extern fingerStartTime để Web tính 6s
// ============================================================

#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <Arduino.h> 
#include <vector>    

extern SemaphoreHandle_t mux; 

// Các biến toàn cục chia sẻ (extern)
extern volatile bool isPaused; 
extern volatile bool modeMeasure; 
extern bool fingerDetected;
extern bool measurementReady; 

// [MỚI] Biến thời gian bắt đầu đặt tay (để Web tính trạng thái Loading)
extern unsigned long fingerStartTime; 

// Biến dữ liệu LIVE
extern double displayBPM;
extern float displaySpO2;
extern float displayTempC;

// Biến dữ liệu FINAL (kết quả chốt)
extern double finalBPM;
extern float finalSpO2;

// Các cờ cảnh báo
extern bool bpmAlert;
extern bool spo2Alert;
extern bool tempAlert;
extern bool overallAlertState;

// Buffer sóng
extern std::vector<double> ppgWaveformBuffer;

// Cấu trúc gói tin gửi cho Task AI
typedef struct {
    char prompt[256]; 
} AIPrompt;

extern QueueHandle_t aiQueue; 
void taskAIProcessor(void *pvParameters); 

// Các hàm public
void setupWebServer();
void broadcastStatus();

#endif