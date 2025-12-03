// ============================================================
// gemini_service.h
// Tệp Header cho module gọi API Google Gemini.
// ============================================================

#ifndef GEMINI_SERVICE_H
#define GEMINI_SERVICE_H

#include <Arduino.h>

/**
 * @brief [BLOCKING] Thực hiện cuộc gọi API đến Gemini.
 * @param userPrompt Câu hỏi (prompt) từ người dùng.
 * @return String Phản hồi từ AI (đã format HTML) hoặc thông báo lỗi.
 */
String callGemini(String userPrompt);

#endif // GEMINI_SERVICE_H