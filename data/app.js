/* ==========================================================
 * app.js
 * Logic phía Client (trình duyệt)
 * - Xử lý WebSocket
 * - Cập nhật UI
 * - Vẽ biểu đồ Chart.js (Jitter Buffer)
 * - Gửi yêu cầu AI
 * ========================================================== */

// === BIẾN TOÀN CỤC ===
var gateway = `ws://${window.location.hostname}/ws`; // Địa chỉ WebSocket
var websocket;
var ppgChart; // Đối tượng biểu đồ
const MAX_CHART_POINTS = 250; // Số điểm tối đa trên biểu đồ

var aiResponseEl; // Biến tham chiếu đến hộp thoại AI

// --- BIẾN ĐỆM CHO BIỂU ĐỒ MƯỢT MÀ (JITTER BUFFER + BATCH RENDER) ---
var jsPpgQueue = []; // Hàng đợi (queue) cho các điểm PPG
var chartRenderInterval = null; // Biến giữ timer
const RENDER_INTERVAL_MS = 20; // (50fps)
const MIN_BUFFER_SIZE = 80; // Buffer an toàn (chờ đủ 80 điểm mới vẽ)
var isPausedJS = false; // Cờ báo trạng thái Paused (phía JS)
const SAMPLES_PER_TICK = 4; // Số mẫu vẽ mỗi lần render (20ms / 5ms-mỗi-điểm = 4 điểm)
// --- KẾT THÚC ---

/** * @brief Khởi tạo kết nối WebSocket. 
 */
function initWebSocket() {
    console.log('Trying to open a WebSocket connection...');
    websocket = new WebSocket(gateway);
    websocket.onopen = onOpen;
    websocket.onclose = onClose;
    websocket.onmessage = onMessage;
}

/** * @brief Xử lý sự kiện khi WebSocket mở. 
 */
function onOpen(event) {
    console.log('Connection opened');
    document.getElementById('status').innerHTML = "CONNECTED";
    document.getElementById('status').className = 'status-running';

    // Kích hoạt lại các nút bấm
    var buttons = document.querySelectorAll('button');
    buttons.forEach(function (btn) {
        btn.disabled = false;
    });
}

/** * @brief Xử lý sự kiện khi WebSocket đóng (tự động kết nối lại). 
 */
function onClose(event) {
    console.log('Connection closed');
    // Chỉ hiển thị DISCONNECTED nếu không phải do chủ động Restart
    if (document.getElementById('status').innerText !== "RESTARTING DEVICE...") {
        document.getElementById('status').innerHTML = "DISCONNECTED";
        document.getElementById('status').className = 'status-no-finger';
    }
    // Thử kết nối lại sau 2 giây
    setTimeout(initWebSocket, 2000);
}

/** * @brief Xử lý tin nhắn nhận được từ WebSocket. 
 * @param event Sự kiện tin nhắn (chứa event.data).
 */
function onMessage(event) {
    var msg = event.data;

    if (msg.startsWith("{")) {
        // 1. Đây là JSON dữ liệu cảm biến
        try {
            var data = JSON.parse(msg);
            updateSensorData(data); // Gọi hàm cập nhật UI
        } catch (e) {
            console.error("Error parsing JSON: ", e);
        }
    } else if (msg.startsWith("AI_RESPONSE:")) {
        // 2. Đây là phản hồi từ AI
        var aiText = msg.substring(12);
        aiResponseEl.innerHTML = aiText; // Hiển thị (đã có <br>)
    } else if (msg.startsWith("AI_ERROR:")) {
        // 3. Lỗi từ AI
        var errorText = msg.substring(9);
        aiResponseEl.innerHTML = `<span style="color:red;"><strong>Lỗi AI:</strong> ${errorText}</span>`;
    }
}

/** * @brief Cập nhật giao diện (UI) với dữ liệu JSON. 
 * @param data Đối tượng JSON nhận từ WebSocket.
 */
function updateSensorData(data) {
    var bpmEl = document.getElementById('bpm');
    var spo2El = document.getElementById('spo2');
    var tempEl = document.getElementById('temp');
    var alertBox = document.getElementById('alert-box');
    var statusEl = document.getElementById('status');

    // 1. Cập nhật giá trị
    bpmEl.innerText = data.bpm;
    spo2El.innerText = data.spo2;
    tempEl.innerText = data.temp;

    // 2. Cập nhật class 'alert-value' (đổi màu số)
    bpmEl.classList.toggle('alert-value', data.bpm_alert);
    spo2El.classList.toggle('alert-value', data.spo2_alert);
    tempEl.classList.toggle('alert-value', data.temp_alert);

    // 3. Cập nhật hộp cảnh báo (Alert Box)
    // Reset classes (giữ lại class cơ bản .alert-box)
    alertBox.className = 'alert-box';

    // Định nghĩa ngưỡng cảnh báo (Client-side)
    const BPM_LOW = 50, BPM_HIGH = 120;
    const SPO2_LOW = 94;
    const TEMP_LOW = 35, TEMP_HIGH = 37.8;

    // Helper: Parse giá trị (trả về null nếu không phải số)
    function parseVal(v) {
        if (v === '--' || v === 'Measuring...' || v === undefined) return null;
        return parseFloat(v);
    }

    var bpmVal = parseVal(data.bpm);
    var spo2Val = parseVal(data.spo2);
    var tempVal = parseVal(data.temp);

    // Logic xác định trạng thái hiển thị
    var showAbnormal = false;
    var showNormal = false;
    var warningMsg = "<strong>⚠️ CẢNH BÁO: Chỉ số bất thường!</strong><br>";

    // Kiểm tra dựa trên dữ liệu ĐANG HIỂN THỊ (bất kể có ngón tay hay không)
    if (data.mode === 'MAX') {
        // Chế độ đo Tim/SpO2
        if (bpmVal !== null && spo2Val !== null) {
            // Có dữ liệu -> Kiểm tra ngưỡng
            if (bpmVal < BPM_LOW || bpmVal > BPM_HIGH) { showAbnormal = true; warningMsg += "- Nhịp tim: " + bpmVal + " bpm<br>"; }
            if (spo2Val < SPO2_LOW) { showAbnormal = true; warningMsg += "- SpO2: " + spo2Val + "%<br>"; }

            if (!showAbnormal) showNormal = true;
        }
    } else {
        // Chế độ đo Nhiệt độ
        if (tempVal !== null) {
            if (tempVal < TEMP_LOW || tempVal > TEMP_HIGH) { showAbnormal = true; warningMsg += "- Nhiệt độ: " + tempVal + " &deg;C"; }
            else showNormal = true;
        }
    }

    // Áp dụng UI
    if (showAbnormal) {
        // --- TRẠNG THÁI: BẤT THƯỜNG (Dựa trên giá trị hiển thị) ---
        alertBox.classList.add('alert-abnormal');
        alertBox.innerHTML = warningMsg;
    } else if (showNormal) {
        // --- TRẠNG THÁI: BÌNH THƯỜNG (Dựa trên giá trị hiển thị) ---
        alertBox.classList.add('alert-normal');
        alertBox.innerHTML = "<strong>✅ TRẠNG THÁI: Bình thường</strong><br>Các chỉ số sức khỏe đều ở mức an toàn.";
    } else {
        // --- KHÔNG CÓ DỮ LIỆU -> TRẠNG THÁI CHỜ/ĐO ---
        if (data.status === 'NO FINGER') {
            alertBox.classList.add('alert-measuring');
            alertBox.innerHTML = "<strong>ℹ️ TRẠNG THÁI: Chờ đo...</strong><br>Vui lòng đặt ngón tay lên cảm biến.";
        } else {
            alertBox.classList.add('alert-measuring');
            alertBox.innerHTML = "<strong>ℹ️ TRẠNG THÁI: Đang đo...</strong><br>Vui lòng giữ ngón tay ổn định.";
        }
    }

    // 4. Cập nhật trạng thái (Status)
    statusEl.innerText = data.status;
    statusEl.className = 'status-' + data.status.toLowerCase().replace(' ', '-'); // (VD: "NO FINGER" -> "status-no-finger")

    // 5. Cập nhật cờ Paused cho Jitter Buffer
    isPausedJS = (data.status === 'PAUSED');

    // 6. Cập nhật biểu đồ (Chỉ thêm vào hàng đợi)
    if (data.mode === 'MAX' && data.ppg_wave && data.ppg_wave.length > 0) {
        // Thêm toàn bộ batch dữ liệu (mảng) vào hàng đợi
        jsPpgQueue.push.apply(jsPpgQueue, data.ppg_wave);
    }

    // 7. Ẩn/Hiện card (Xóa queue khi đổi mode/mất ngón tay)
    if (data.mode === 'MAX') {
        // Hiện card MAX và Chart
        document.getElementById('max-card').style.display = 'block';
        document.getElementById('chart-card').style.display = 'block';
        // Ẩn card TEMP
        document.getElementById('temp-card').style.display = 'none';
    } else {
        // Ẩn card MAX và Chart
        document.getElementById('max-card').style.display = 'none';
        document.getElementById('chart-card').style.display = 'none';
        // Hiện card TEMP
        document.getElementById('temp-card').style.display = 'block';
        jsPpgQueue = []; // XÓA HÀNG ĐỢI KHI ĐỔI MODE
    }

    // Nếu không có ngón tay, cũng xóa hàng đợi
    if (data.status === 'NO FINGER') {
        jsPpgQueue = [];
    }
}

/** * @brief Khởi tạo biểu đồ Chart.js. 
 */
function initChart() {
    var ctx = document.getElementById('ppgChart').getContext('2d');

    // Tạo màu gradient cho nền biểu đồ
    var gradient = ctx.createLinearGradient(0, 0, 0, 300);
    gradient.addColorStop(0, 'rgba(255, 59, 48, 0.6)');
    gradient.addColorStop(1, 'rgba(255, 59, 48, 0.05)');

    ppgChart = new Chart(ctx, {
        type: 'line',
        data: {
            labels: [], // Trục X (không hiển thị)
            datasets: [{
                label: 'PPG Signal (V)',
                data: [], // Trục Y (dữ liệu)
                borderColor: 'rgba(255, 59, 48, 1.0)',
                borderWidth: 2,
                fill: true,
                backgroundColor: gradient,
                pointRadius: 0, // Không vẽ điểm
                tension: 0.1 // Làm mượt đường
            }]
        },
        options: {
            animation: false, // Tắt animation để tăng hiệu suất
            scales: {
                x: { display: false }, // Ẩn trục X
                y: {
                    display: true,
                    beginAtZero: false,
                    ticks: {
                        display: true,
                        // (ĐÃ TRỞ LẠI) Format nhãn trục Y (vd: 1.23 V)
                        callback: function (value, index, values) {
                            return value.toFixed(2) + ' V';
                        }
                    },
                    grid: { color: '#eee' }
                }
            },
            plugins: { legend: { display: false } } // Ẩn chú thích
        }
    });
}
/** * @brief Vòng lặp render biểu đồ (50fps) từ Jitter Buffer. 
 * @note Được gọi bởi setInterval (20ms/lần).
 */
function renderChartLoop() {

    // 1. Jitter buffer check
    // Nếu đang pause, hoặc buffer chưa đủ lớn, thì không vẽ
    if (isPausedJS || jsPpgQueue.length < MIN_BUFFER_SIZE) {
        return;
    }

    // 2. Lấy số điểm để vẽ (tối đa SAMPLES_PER_TICK)
    var pointsToPull = Math.min(jsPpgQueue.length, SAMPLES_PER_TICK);
    if (pointsToPull === 0) return;

    // Lấy mảng dữ liệu hiện tại của biểu đồ
    var chartData = ppgChart.data.datasets[0].data;
    var chartLabels = ppgChart.data.labels;

    var pointsPushed = 0;
    // 3. Thêm điểm mới
    for (var i = 0; i < pointsToPull; i++) {
        var point = jsPpgQueue.shift(); // Lấy 1 điểm từ đầu hàng đợi
        if (point === undefined) continue;

        // (ĐÃ TRỞ LẠI) Thêm điểm (giá trị double) trực tiếp
        chartData.push(point);
        chartLabels.push(''); // Thêm nhãn rỗng
        pointsPushed++;
    }

    if (pointsPushed === 0) return;

    // 4. Xóa điểm cũ (chỉ xóa đúng số lượng đã thêm)
    if (chartData.length > MAX_CHART_POINTS) {
        chartData.splice(0, pointsPushed);
        chartLabels.splice(0, pointsPushed);
    }

    // 5. Cập nhật biểu đồ CHỈ MỘT LẦN (quan trọng)
    ppgChart.update('none'); // 'none' = không có animation
}

/** * @brief Gửi câu hỏi AI tùy chỉnh. 
 */
function sendAIQuery() {
    var queryInput = document.getElementById('ai-query-input');
    var queryText = queryInput.value.trim();
    if (queryText.length > 0) {
        websocket.send("AI_QUERY:" + queryText);
        // Hiển thị loading
        aiResponseEl.innerHTML = '<span class="loading-text">Đang hỏi AI, vui lòng chờ...</span>';
        queryInput.value = ""; // Xóa input
    }
}

/** * @brief Gửi yêu cầu chuẩn đoán AI (dựa trên chỉ số). 
 */
function sendAIDiagnosis() {
    var bpm = document.getElementById('bpm').innerText;
    var spo2 = document.getElementById('spo2').innerText;
    var temp = document.getElementById('temp').innerText;

    // Kiểm tra xem đang ở chế độ nào dựa vào hiển thị của thẻ card
    var isMaxMode = document.getElementById('max-card').style.display !== 'none';

    // LOGIC KIỂM TRA MỚI:
    if (isMaxMode) {
        // Nếu ở chế độ MAX (Đo tim), bắt buộc phải có BPM và SpO2
        if (bpm === '--' || spo2 === '--') {
            aiResponseEl.innerHTML = '<span style="color:red;">Lỗi: Chưa có dữ liệu nhịp tim/SpO2. Vui lòng đo trước.</span>';
            return;
        }
    } else {
        // Nếu ở chế độ TEMP (Đo nhiệt độ), chỉ cần kiểm tra Temp
        if (temp === '--') {
            aiResponseEl.innerHTML = '<span style="color:red;">Lỗi: Chưa có dữ liệu nhiệt độ. Vui lòng đợi cảm biến đọc xong.</span>';
            return;
        }
    }

    // Gửi tín hiệu để ESP32 tự lấy số liệu và tạo prompt
    websocket.send("AI_DIAGNOSE");
    aiResponseEl.innerHTML = '<span class="loading-text">Đang gửi chỉ số cho AI, vui lòng chờ...</span>';
}
/** * @brief Xử lý nhấn nút Restart (có confirm).
 */
function handleRestart() {

    // HỎI XÁC NHẬN TRƯỚC
    if (confirm("Bạn có chắc chắn muốn khởi động lại thiết bị không?")) {

        // 1. Cung cấp phản hồi tức thì
        document.getElementById('status').innerHTML = "RESTARTING DEVICE...";
        document.getElementById('status').className = 'status-no-finger';

        // 2. Vô hiệu hóa tất cả các nút bấm
        var buttons = document.querySelectorAll('button');
        buttons.forEach(function (btn) {
            btn.disabled = true;
        });

        // 3. Gửi lệnh đi
        websocket.send("RESTART");
    }
    // Nếu người dùng bấm "Cancel", không làm gì cả.
}


/** * @brief Hàm chạy khi trang tải xong (window.onload). 
 * @note Gán sự kiện cho các nút.
 */
window.onload = function () {
    // 1. Khởi tạo
    initWebSocket();
    initChart();

    // 2. Lấy tham chiếu
    aiResponseEl = document.getElementById('ai-response-box');

    // 3. Gán sự kiện cho các nút
    document.getElementById('btn-pause').onclick = function () { websocket.send("PAUSE"); }
    document.getElementById('btn-mode').onclick = function () { websocket.send("MODE"); }
    document.getElementById('btn-restart').onclick = handleRestart;

    // Nút AI
    document.getElementById('btn-ai-query').onclick = sendAIQuery;
    document.getElementById('btn-ai-diagnose').onclick = sendAIDiagnosis;

    // 4. KÍCH HOẠT VÒNG LẶP RENDER (50 FPS)
    if (chartRenderInterval) clearInterval(chartRenderInterval);
    chartRenderInterval = setInterval(renderChartLoop, RENDER_INTERVAL_MS);
};