// =============================================================
// HG_CONFIG - chân cắm + các mốc thời gian, dùng chung cho mọi ESP
// -------------------------------------------------------------
// "Kênh" trong app (1..16) = chân nào trên ESP:
//   Kênh 1..8  -> chân GPIO trực tiếp (bảng dưới, chọn cho GỌN DÂY)
//   Kênh 9..16 -> mạch mở rộng PCA9685 (cổng 0..7), nối qua I2C
// App hiện đúng bảng này trong "Phiếu đấu dây" (app/js/core/protocol.js).
// ĐỔI BẢNG NÀY THÌ PHẢI ĐỔI CẢ BÊN APP.
// =============================================================
#pragma once
#include <Arduino.h>

#define HG_FW_VERSION "0.4.2"

// Cập nhật qua mạng: ESP trung tâm CHỈ tải firmware từ địa chỉ bắt đầu bằng chuỗi này,
// và chỉ cài khi mã SHA-256 khớp với mã app gửi kèm (app đọc từ firmware/bin/manifest.json).
#define HG_OTA_URL_PREFIX "https://thaidat-deptrai.github.io/HomeGlass/firmware/bin/"

#if defined(CONFIG_IDF_TARGET_ESP32C3)
// ESP32-C3 super mini (cổng USB hướng lên, đọc từ trên xuống):
//   Cạnh có chân nguồn: 5V GND 3V3 [4] [3] (2) [1] [0]   <- kênh 1-4 (hợp cho servo: sát GND)
//   Cạnh còn lại:       [5] [6] [7] (8) (9) [10] 20 21    <- kênh 5-8; 20/21 = I2C (SDA/SCL)
//   (2), (8), (9) là chân khởi động -> KHÔNG dùng. 8 = đèn xanh trên mạch, 9 = nút BOOT.
static const int8_t HG_CH_PINS[8] = {4, 3, 1, 0, 5, 6, 7, 10};
#define HG_I2C_SDA 20
#define HG_I2C_SCL 21
#define HG_LED_PIN 8
#define HG_LED_ACTIVE_LOW 1
#define HG_LED_RGB 0
#define HG_BUTTON_PIN 9
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
// ESP32-S3 DevKitC-1 N16R8: 1 hàng chân liền nhau 4 5 6 7 15 16 17 18, I2C ngay sau (8, 9).
// Tránh 26-37 (bộ nhớ PSRAM/flash), 0/3/45/46 (chân khởi động), 19/20 (USB).
static const int8_t HG_CH_PINS[8] = {4, 5, 6, 7, 15, 16, 17, 18};
#define HG_I2C_SDA 8
#define HG_I2C_SCL 9
#define HG_LED_PIN 48          // đèn RGB trên mạch (bản v1.1 là chân 38: sửa ở đây nếu đèn không sáng)
#define HG_LED_ACTIVE_LOW 0
#define HG_LED_RGB 1
#define HG_BUTTON_PIN 0
#else
#error "Chỉ hỗ trợ ESP32-C3 (ESP phòng) và ESP32-S3 (ESP trung tâm)"
#endif

#define HG_MAX_DEVICES 16      // tối đa thiết bị trên 1 ESP
#define HG_PCA9685_ADDR 0x40

// ----- Đèn cầu thang (ESP phòng có thiết bị "cầu thang" trong bảng kênh, xem docs/cau-thang.md) -----
// Mỗi ESP: 1 cầu thang, tối đa 16 bậc, 1 mạch mở rộng: PCA9685 (0x40, chỉnh sáng) hoặc MCP23017 (0x20, bật/tắt).
// Bậc 1 (dưới cùng) = cổng 0 (PCA9685 kênh 0 / MCP23017 GPA0), bậc 9 = cổng 8 (GPB0)...
#define HG_MCP23017_ADDR 0x20
#define HG_STAIRS_MAX_STEPS 16
static const uint8_t HG_STAIRS_PCA_PRESCALE = 5;   // 25 MHz / (4096 * (5+1)) ≈ 1 kHz cho LED (servo là 50 Hz: đừng cắm chung 1 mạch)
static const float HG_STAIRS_GAMMA = 2.2f;          // mắt người: sáng đều tay, mờ dần mượt
static const uint16_t HG_STAIRS_FADE_MS = 280;      // mỗi bậc sáng/tắt dần trong bao lâu (giống app)
// Giới hạn dòng điện: nguồn 12V 15A dùng chung cho 2 cầu thang -> mỗi ESP tối đa 7,5 A.
// PCA9685: tự giảm đều độ sáng nếu vượt. MCP23017 (chỉ bật/tắt) KHÔNG giảm được -> chỉ báo log.
static const uint16_t HG_STAIRS_STEP_MA = 1000;     // 1 bậc sáng 100% (LED 1 m) ăn bao nhiêu mA
static const uint16_t HG_STAIRS_BUDGET_MA = 7500;   // tổng tối đa cho 1 ESP cầu thang
static const uint8_t HG_STAIRS_MAX_PCT = 100;       // độ sáng tối đa cho phép (%)
// Cảm biến khoảng cách VL53L0X (I2C chung với mạch mở rộng), mỗi đầu cầu thang 1 con.
// Cùng địa chỉ gốc 0x29 -> dùng chân XSHUT bật lần lượt rồi đổi địa chỉ.
#define HG_STAIRS_XSHUT_BOTTOM 4   // XSHUT cảm biến chân cầu thang (dưới)
#define HG_STAIRS_XSHUT_TOP 3      // XSHUT cảm biến đầu cầu thang (trên)
#define HG_VL53_ADDR_BOTTOM 0x30
#define HG_VL53_ADDR_TOP 0x31
static const uint32_t HG_STAIRS_I2C_HZ = 100000;    // dây I2C dài -> chạy chậm cho chắc

// ----- Mốc thời gian (ms) -----
static const uint32_t HG_BEACON_MS = 2000;        // trung tâm phát "tôi ở đây" + giờ chuẩn
static const uint32_t HG_HEARTBEAT_MS = 10000;    // ESP phòng báo sức khỏe (app coi mất kết nối sau 30 giây)
static const uint32_t HG_NODE_TIMEOUT_MS = 35000; // trung tâm coi ESP phòng mất kết nối
static const uint32_t HG_LINK_LOST_MS = 12000;    // ESP phòng không thấy trung tâm -> dò lại kênh WiFi
static const uint32_t HG_HEALTH_MS = 60000;       // gửi báo cáo sức khỏe lên app
static const uint32_t HG_FACTORY_HOLD_MS = 10000; // giữ nút BOOT 10 giây = xóa cấu hình

// ----- Nhiệt độ chip (°C) -----
static const float HG_TEMP_WARN = 70.0f;          // báo vàng trên app
static const float HG_TEMP_HOT = 80.0f;           // tự giảm công suất phát sóng để mát lại

// ----- Servo SG90 -----
static const uint16_t HG_SERVO_MIN_US = 500;      // xung ứng với 0°
static const uint16_t HG_SERVO_MAX_US = 2400;     // xung ứng với 180°
static const uint16_t HG_SERVO_MOVE_MS = 450;     // thời gian gạt tới góc BẬT/TẮT
static const uint16_t HG_SERVO_REST_MS = 350;     // thời gian về góc nghỉ rồi NGẮT xung (servo hết tốn điện, hết nóng)
