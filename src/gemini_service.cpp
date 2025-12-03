// ============================================================
// gemini_service.cpp
// Module này chứa logic gọi API Gemini (blocking).
// ============================================================

// --- KHỐI KHAI BÁO THƯ VIỆN ---
#include "gemini_service.h"
#include <WiFi.h> // Cần để kiểm tra WiFi.status()
#include <HTTPClient.h>       // Thư viện HTTP Client
#include <WiFiClientSecure.h> // Thư viện cho HTTPS
#include <ArduinoJson.h>      // Thư viện xử lý JSON

// --- CẤU HÌNH API GEMINI ---
// (ĐÃ SỬA) Nạp tự động từ file .env qua platformio.ini
const char* Gemini_Token = GEMINI_API_KEY; 
const char* Gemini_Max_Tokens = "1000";
const char* API_URL = "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent";


/**
 * @brief [BLOCKING] Thực hiện cuộc gọi API đến Gemini.
 * @note Hàm này sẽ block task gọi nó (taskAIProcessor) cho đến khi nhận
 * được phản hồi hoặc timeout.
 * @param userPrompt Câu hỏi (prompt) từ người dùng.
 * @return String Phản hồi từ AI (đã format HTML) hoặc chuỗi "Lỗi:..."
 */
String callGemini(String userPrompt) {
    String responseAnswer = "";
    
    // 1. Kiểm tra WiFi
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Gemini Error: WiFi not connected.");
        return "Lỗi: Mất kết nối WiFi, không thể gọi AI.";
    }

    // 2. Khởi tạo Client
    HTTPClient https;
    WiFiClientSecure *client = new WiFiClientSecure;

    if (client) {
        // Bỏ qua xác minh SSL (cần thiết cho ESP32 do hạn chế bộ nhớ chứng chỉ)
        client->setInsecure(); 

        if (https.begin(*client, API_URL)) {
            // 3. Thêm Headers (Key API và Content-Type)
            https.addHeader("x-goog-api-key", Gemini_Token);
            https.addHeader("Content-Type", "application/json; charset=utf-8");

            // 4. Tạo JSON Payload (request body)
            DynamicJsonDocument requestDoc(1024);

            // 4a. System Instruction (định nghĩa vai trò của AI là bác sĩ)
            JsonObject systemInstruction = requestDoc.createNestedObject("system_instruction");
            systemInstruction["parts"].createNestedObject()["text"] = "Bạn đóng vai trò là một bác sĩ cá nhân. Hãy đưa ra lời khuyên súc tích (chỉ 2-3 câu) dựa trên các chỉ số sức khỏe hoặc câu hỏi mà người dùng cung cấp. Luôn trả lời bằng tiếng Việt.";
            
            // 4b. User Prompt (câu hỏi người dùng gửi lên)
            JsonObject userContent = requestDoc["contents"].createNestedArray().createNestedObject();
            userContent["role"] = "user";
            userContent["parts"].createNestedObject()["text"] = userPrompt; 
            
            // 4c. Cấu hình giới hạn token
            JsonObject genConfig = requestDoc.createNestedObject("generationConfig");
            genConfig["maxOutputTokens"] = (String)Gemini_Max_Tokens;

            String payload;
            serializeJson(requestDoc, payload);

            // 5. Gửi yêu cầu POST (Blocking)
            int httpCode = https.POST(payload);
            
            if (httpCode == HTTP_CODE_OK) {
                // 6. THÀNH CÔNG: Phân tích JSON trả về
                String responsePayload = https.getString();
                DynamicJsonDocument doc(2048); 
                DeserializationError error = deserializeJson(doc, responsePayload);

                if (error) {
                    Serial.print("deserializeJson() failed: ");
                    Serial.println(error.c_str());
                    responseAnswer = "Lỗi: Không thể phân tích phản hồi từ AI.";
                } else {
                    // 7. Trích xuất câu trả lời text
                    if (doc.containsKey("candidates")) {
                        const char* text = doc["candidates"][0]["content"]["parts"][0]["text"];
                        responseAnswer = String(text);
                        responseAnswer.replace("\n", "<br>"); // Format HTML xuống dòng cho web
                    } else {
                        // Lỗi API (thường là sai Key hoặc cấu hình)
                        Serial.println("Loi: API tra ve (co the la loi xac thuc):");
                        serializeJsonPretty(doc, Serial);
                        responseAnswer = "Lỗi: API trả về không hợp lệ (Kiểm tra Key hoặc Cấu hình).";
                    }
                }
            } else {
                // 8. THẤT BẠI (Lỗi HTTP)
                Serial.printf("[HTTPS] POST... failed, code: %d\n", httpCode);
                String errorPayload = https.getString();
                Serial.println(errorPayload);
                responseAnswer = "Lỗi: Không thể gửi yêu cầu đến API (Mã lỗi: " + String(httpCode) + ").";
            }
            
            https.end();
        } else {
            Serial.printf("[HTTPS] Unable to connect (https.begin failed)\n");
            responseAnswer = "Lỗi: Không thể khởi tạo kết nối HTTPS.";
        }
        
        // 9. Giải phóng bộ nhớ client
        delete client; 
    } else {
        Serial.println("Error: Not enough memory for WiFiClientSecure");
        responseAnswer = "Lỗi: Không đủ bộ nhớ cho kết nối bảo mật.";
    }
    
    // 10. Trả về kết quả
    return responseAnswer;
}