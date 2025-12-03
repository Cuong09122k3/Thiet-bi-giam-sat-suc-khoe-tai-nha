// ============================================================
// algorithm.h
// Khai báo các biến và hàm liên quan đến thuật toán BPM và SpO2
// ============================================================
#ifndef ALGORITHM_H
#define ALGORITHM_H

// --- KHỐI KHAI BÁO THƯ VIỆN ---
#include <Arduino.h>
#include "arduinoFFT.h" // Cần khai báo để dùng ArduinoFFT

// --- HẰNG SỐ THUẬT TOÁN ---
#define IR_THRESHOLD 30000  // Ngưỡng phát hiện ngón tay (dựa trên giá trị IR)
#define PULSE_SAMPLES 256   // Kích thước buffer FFT (phải là lũy thừa của 2)
#define SAMPLE_FREQ 50     // Tần số lấy mẫu (Hz)
const int Num = 100;        // Số mẫu tích lũy để tính SpO2 (RMS)

// --- KHAI BÁO 'EXTERN' CHO CÁC BIẾN THUẬT TOÁN ---
// (Các biến này được định nghĩa bộ nhớ trong algorithm.cpp, ở đây chỉ khai báo để main.cpp dùng được)

// Biến cho FFT (BPM)
extern double redArray[PULSE_SAMPLES]; // Buffer lưu tín hiệu RED đã qua lọc (Input cho FFT)
extern double vReal[PULSE_SAMPLES];    // Phần thực FFT
extern double vImag[PULSE_SAMPLES];    // Phần ảo FFT
extern double beatsPerMinute;          // Kết quả BPM thô tính được
extern int idx_fft;                   // Con trỏ vị trí hiện tại trong buffer FFT

// Biến cho RMS (SpO2)
extern double avered, aveir;         // Giá trị DC (thành phần một chiều) của RED và IR
extern double sumirrms, sumredrms;   // Tổng bình phương thành phần AC (dùng tính RMS)
extern int idx_spo2;                // Đếm số mẫu cho thuật toán SpO2
extern float ESpO2;                 // Kết quả SpO2 cuối cùng (đã lọc mượt)
extern bool spo2_valid;             // Cờ báo kết quả SpO2 có hợp lệ không

// --- BIẾN CHO BỘ LỌC BANDPASS ---
// (Lưu trạng thái của bộ lọc IIR để dùng cho mẫu tiếp theo)
extern double lpf_y_prev; // Trạng thái bộ lọc Low-pass
extern double hpf_y_prev; // Trạng thái bộ lọc High-pass (output trước đó)
extern double hpf_x_prev; // Trạng thái bộ lọc High-pass (input trước đó)
// ---

// --- KHAI BÁO 'EXTERN' CHO HẰNG SỐ NGƯỠNG ---
// Các giới hạn sinh lý để kẹp giá trị đầu ra
extern const double BPM_MIN;
extern const double BPM_MAX;
extern const float SPO2_MIN;
extern const float SPO2_MAX;

// --- KHAI BÁO INSTANCE THƯ VIỆN ---
extern arduinoFFT FFT;

// --- KHAI BÁO CÁC HÀM PUBLIC (để main.cpp gọi) ---

/**
 * @brief Xử lý 1 mẫu (RED, IR) để tính toán SpO2.
 * @param fred Giá trị thô của LED Đỏ.
 * @param fir Giá trị thô của LED Hồng ngoại.
 */
void processSpO2(double fred, double fir);

/**
 * @brief Xử lý 1 mẫu (RED) để tính toán BPM.
 * @param fred Giá trị thô của LED Đỏ.
 */
void processBPM(double fred);

/**
 * @brief Đặt lại tất cả các buffer và trạng thái thuật toán.
 * @note Được gọi khi phát hiện ngón tay (mới đặt vào hoặc rút ra) để xóa dữ liệu rác.
 */
void resetSignalBuffers();

#endif // ALGORITHM_H