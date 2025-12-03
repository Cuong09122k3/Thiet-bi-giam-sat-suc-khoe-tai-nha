// ============================================================
// algorithm.cpp
// Triển khai các thuật toán xử lý tín hiệu
// 1. Bộ lọc Bandpass (IIR)
// 2. Thuật toán SpO2 (dựa trên DC/AC RMS)
// 3. Thuật toán BPM (dựa trên FFT)
// ============================================================

#include "algorithm.h"
#include <math.h> // Cần cho sqrt()

// --- KHỞI TẠO BIẾN TOÀN CỤC CHO THUẬT TOÁN ---
// Buffer FFT
double redArray[PULSE_SAMPLES];
double vReal[PULSE_SAMPLES];
double vImag[PULSE_SAMPLES];
double beatsPerMinute = 0;   // Kết quả BPM thô từ FFT
double lastBPM = 75.0;       // Giá trị BPM cuối (biến đệm)
int idx_fft = 0;             // Chỉ số buffer FFT

// Biến tích lũy cho SpO2 (DC, RMS)
double avered = 0.0, aveir = 0.0;     // Thành phần DC (lọc chậm)
double sumirrms = 0.0, sumredrms = 0.0; // Tổng bình phương thành phần AC
int idx_spo2 = 0;                     // Chỉ số buffer SpO2
float ESpO2 = 97.0;                   // SpO2 đã lọc (Exponential Smoothing)
float lastSpO2 = 97.0;                // Giá trị SpO2 cuối (không dùng)
bool spo2_valid = false;              // Cờ báo SpO2 hợp lệ
 
// Hệ số lọc IIR để bám theo thành phần DC (DC Tracker)
// frate=0.992 (cho 0.25Hz cutoff @ 200Hz Fs) -> Giúp tách DC khỏi AC
double frate = 0.992; 
// Hệ số lọc IIR (làm mượt kết quả SpO2)
double FSpO2 = 0.7; 

// --- BIẾN VÀ HẰNG SỐ CHO BỘ LỌC BANDPASS ---
// (Giả sử Fs = 200Hz, dựa trên cấu hình MAX)

// 1. Low-pass filter @ 5Hz (Loại bỏ nhiễu cao tần)
// alpha = exp(-2*pi*f_c/Fs) = exp(-2*pi*5/200) = 0.854
const double LPF_ALPHA = 0.854;
double lpf_y_prev = 0.0; // Trạng thái (output) của LPF

// 2. High-pass filter @ 0.5Hz (Loại bỏ DC & trôi đường nền)
// alpha = exp(-2*pi*f_c/Fs) = exp(-2*pi*0.5/200) = 0.984
const double HPF_ALPHA = 0.984; 
double hpf_y_prev = 0.0; // Trạng thái (output) của HPF
double hpf_x_prev = 0.0; // Trạng thái (input) của HPF
// ---

// --- NGƯỠNG SINH LÝ HỌC ---
// Dùng để kẹp (constrain) giá trị cuối cùng, loại bỏ kết quả phi lý
const double BPM_MIN = 40.0;
const double BPM_MAX = 180.0;
const float SPO2_MIN = 80.0;
const float SPO2_MAX = 100.0;

// --- KHỞI TẠO INSTANCE THƯ VIỆN FFT ---
arduinoFFT FFT;

/**
 * @brief Xử lý tính toán SpO2 (dựa trên RMS và DC).
 * @note Tính toán "Tỷ lệ của các tỷ lệ" (Ratio of Ratios - R).
 * R = (AC_red / DC_red) / (AC_ir / DC_ir)
 */
void processSpO2(double fred, double fir) {
    // 1. Kiểm tra ngưỡng (nếu tín hiệu quá yếu coi như không có ngón tay -> reset)
    if (fir < IR_THRESHOLD) {
        idx_spo2 = 0;
        sumredrms = 0.0;
        sumirrms = 0.0;
        spo2_valid = false;
        avered = 0.0;
        aveir = 0.0;
        return;
    }

    // 2. Cập nhật thành phần DC (DC Tracker - IIR Low-pass Filter)
    // Dùng frate = 0.992 để lọc rất chậm, lấy trung bình dài hạn
    if (avered <= 0.0) avered = fred; // Khởi tạo nếu là mẫu đầu tiên
    if (aveir <= 0.0) aveir = fir; 
    avered = (frate * avered) + ((1.0 - frate) * fred);
    aveir = (frate * aveir) + ((1.0 - frate) * fir); 

    // 3. Tích lũy tổng bình phương AC
    // AC = (Tín hiệu hiện tại) - (Thành phần DC)
    sumredrms += (fred - avered) * (fred - avered);
    sumirrms += (fir - aveir) * (fir - aveir);

    // 4. Tính toán mỗi `Num` (100) mẫu
    idx_spo2++;
    if (idx_spo2 >= Num) {
        // Chỉ tính nếu các giá trị hợp lệ (tránh chia cho 0)
        if (sumredrms > 0 && sumirrms > 0 && avered > 0 && aveir > 0) {
            
            // a. Tính R (AC_rms_red / DC_red) / (AC_rms_ir / DC_ir)
            double R = (sqrt(sumredrms) / avered) / (sqrt(sumirrms) / aveir);
            
            // b. Tính SpO2 (Công thức hiệu chuẩn tuyến tính thực nghiệm)
            double SpO2_calc = 110.0 - 25.0 * R;
            SpO2_calc = constrain(SpO2_calc, 50.0, 100.0); // Kẹp giá trị
            
            // c. Lọc kết quả (làm mượt bằng Exponential Smoothing)
            ESpO2 = (FSpO2 * ESpO2) + (1.0 - FSpO2) * SpO2_calc;
            spo2_valid = true;
            lastSpO2 = ESpO2;
        }
        
        // d. Reset bộ tích lũy cho chu kỳ đo tiếp theo
        idx_spo2 = 0;
        sumredrms = 0.0;
        sumirrms = 0.0;
    }
}

/**
 * @brief Xử lý tính toán BPM (dùng FFT).
 * @note Chạy bộ lọc Bandpass (HPF 0.5Hz + LPF 5Hz)
 * Sau đó đưa vào buffer FFT.
 */
void processBPM(double fred) {
    // 1. BỘ LỌC HIGH-PASS (0.5Hz) - (Loại bỏ DC/Trôi đường nền)
    // Công thức IIR HPF: y[n] = alpha * (y[n-1] + x[n] - x[n-1])
    hpf_y_prev = HPF_ALPHA * (hpf_y_prev + fred - hpf_x_prev);
    hpf_x_prev = fred; // Lưu trạng thái input cho vòng lặp sau
    double ac_signal = hpf_y_prev; // Tín hiệu đã lọc DC/trôi

    // 2. BỘ LỌC LOW-PASS (5Hz) - (Loại bỏ nhiễu cao tần/nhiễu điện)
    // Công thức IIR LPF: y[n] = (1-alpha)*x[n] + alpha*y[n-1]
    lpf_y_prev = (1.0 - LPF_ALPHA) * ac_signal + (LPF_ALPHA * lpf_y_prev);
    double filtered_signal = lpf_y_prev; // Tín hiệu sạch

    // 3. Thêm tín hiệu đã lọc vào buffer FFT
    redArray[idx_fft] = filtered_signal;
    idx_fft++;

    // 4. In tín hiệu ra Serial (dùng để Debug trên Serial Plotter)
    //Serial.println(filtered_signal); //tín hiệu đã lọc
    Serial.println(fred); //tín hiệu thô
    
    // 5. Khi buffer FFT đầy (256 mẫu)
    if (idx_fft >= PULSE_SAMPLES) {
        idx_fft = 0; // Reset chỉ số
        
        // 6. Chuẩn bị dữ liệu FFT (Copy vào phần thực, phần ảo = 0)
        for (int i = 0; i < PULSE_SAMPLES; i++) {
            vReal[i] = redArray[i]; 
            vImag[i] = 0.0;         
        }
        
        // 7. Chạy FFT
        FFT = arduinoFFT(vReal, vImag, PULSE_SAMPLES, SAMPLE_FREQ);
        FFT.Windowing(FFT_WIN_TYP_HAMMING, FFT_FORWARD); // Áp dụng cửa sổ Hamming để giảm rò rỉ phổ
        FFT.Compute(FFT_FORWARD); // Tính FFT
        FFT.ComplexToMagnitude(); // Chuyển đổi sang Độ lớn (Magnitude)
        
        // 8. Tìm đỉnh (Major Peak) và tính BPM
        double peak = FFT.MajorPeak(); // Tìm tần số có năng lượng lớn nhất
        if (peak > 0.0) {
            beatsPerMinute = peak * 60.0; // (Tần số Hz) * 60 = BPM
        }
    }
}

/**
 * @brief Đặt lại tất cả các buffer và trạng thái thuật toán.
 */
void resetSignalBuffers() {
    // Reset buffer FFT
    idx_fft = 0;
    for (int i = 0; i < PULSE_SAMPLES; i++) {
        redArray[i] = 0.0;
        vReal[i] = 0.0;
        vImag[i] = 0.0;
    }
    
    // Reset buffer SpO2
    idx_spo2 = 0;
    sumredrms = 0.0;
    sumirrms = 0.0;
    avered = 0.0;
    aveir = 0.0;
    
    // Reset trạng thái bộ lọc
    lpf_y_prev = 0.0;
    hpf_y_prev = 0.0;
    hpf_x_prev = 0.0;
}