// ============================================================
// gemini_service.h
// Tệp Header cho module gọi API Google Gemini.
// ============================================================

#ifndef GEMINI_SERVICE_H
#define GEMINI_SERVICE_H

#include <Arduino.h>

/**
 * [BLOCKING] Thực hiện cuộc gọi API đến Gemini.
 * userPrompt Câu hỏi (prompt) từ người dùng.
 * String Phản hồi từ AI (đã format HTML) hoặc thông báo lỗi.
 */
String callGemini(String userPrompt);

#endif // GEMINI_SERVICE_H