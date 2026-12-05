// =============================================================
// HG_MSGS - các gói tin ESP-NOW giữa ESP trung tâm và ESP phòng
// -------------------------------------------------------------
// Mỗi gói: [đầu gói 14 byte][nội dung][chữ ký 8 byte]
// Chữ ký = HMAC-SHA256 bằng khóa chung HG_NET_KEY -> ESP lạ / kẻ gian
// không giả được lệnh. Có số thứ tự + giờ để chặn "phát lại" gói cũ.
// Gói gửi riêng (unicast) còn được MÃ HÓA bằng khóa ESP-NOW.
// ĐỔI CẤU TRÚC Ở ĐÂY = phải nạp lại cả trung tâm lẫn ESP phòng (tăng HG_LINK_VER).
// =============================================================
#pragma once
#include <Arduino.h>
#include "hg_config.h"

namespace hg {

static const uint8_t HG_LINK_MAGIC = 0xA7;
static const uint8_t HG_LINK_VER = 1;
static const uint8_t HG_MASTER_ID = 0;
static const uint8_t HG_ANY_ID = 0xFF;        // gửi cho tất cả (beacon, hello)

enum MsgType : uint8_t {
    MSG_BEACON = 1,     // trung tâm -> tất cả: "tôi ở đây", kênh WiFi, giờ chuẩn
    MSG_HELLO = 2,      // ESP phòng -> tất cả: "tôi vừa vào mạng"
    MSG_CONFIG = 3,     // trung tâm -> ESP phòng: bảng kênh
    MSG_CMD = 4,        // trung tâm -> ESP phòng: bật / tắt 1 thiết bị
    MSG_ACK = 5,        // ESP phòng -> trung tâm: đã nhận lệnh
    MSG_STATE = 6,      // ESP phòng -> trung tâm: thiết bị đã BẬT/TẮT xong
    MSG_HEARTBEAT = 7,  // ESP phòng -> trung tâm: sức khỏe + trạng thái mọi kênh
    MSG_NODECMD = 8,    // trung tâm -> ESP phòng: khởi động lại, nháy đèn, xóa cấu hình
    MSG_LOG = 9,        // ESP phòng -> trung tâm: báo lỗi (hiện trong Nhật ký lỗi của app)
    // ----- Đèn cầu thang (từ 0.4.0). Bản cũ không biết -> tự bỏ qua. -----
    MSG_STAIRS_CFG = 10,  // trung tâm -> phòng: cài đặt cầu thang (độ sáng, hiệu ứng, ban đêm...)
    MSG_STAIRS_INFO = 11, // phòng -> trung tâm: đang giữ cài đặt nào (mã CRC) + phần cứng có đủ không
    MSG_EVENT = 12,       // phòng -> trung tâm: sự kiện (cảm biến thấy người đi lên / xuống)
    // ----- Cảm biến tự khai báo trong app (từ 0.5.0, xem docs/tu-dong.md) -----
    MSG_SENSORS_CFG = 13, // trung tâm -> phòng: danh sách cảm biến cắm trên ESP này
    MSG_SENSOR = 14,      // phòng -> trung tâm: giá trị mới / sự kiện (bấm, giữ...) của 1 cảm biến
    MSG_SENSOR_INFO = 15, // phòng -> trung tâm: đang giữ danh sách nào (CRC) + cảm biến nào đọc được
    // ----- Cập nhật firmware qua mạng (OTA): trung tâm gửi file cho ESP phòng từng mẩu -----
    // ESP phòng bản cũ không biết các loại gói này -> tự bỏ qua (không hỏng gì).
    MSG_OTA_BEGIN = 20, // trung tâm -> phòng: chuẩn bị nhận file (dung lượng + mã SHA-256)
    MSG_OTA_DATA = 21,  // trung tâm -> phòng: 1 mẩu file (vị trí + dữ liệu)
    MSG_OTA_END = 22,   // trung tâm -> phòng: hết file -> kiểm tra SHA-256, khởi động bản mới
    MSG_OTA_ACK = 23,   // phòng -> trung tâm: đã nhận tới đâu / lỗi gì
    MSG_OTA_ABORT = 24, // trung tâm -> phòng: hủy cập nhật, giữ bản đang chạy
};

enum Act : uint8_t { ACT_NONE = 0, ACT_SERVO = 1, ACT_RELAY = 2, ACT_STAIRS = 3 };
static const uint8_t FLAG_RELAY_LOW = 0x01;   // relay kích mức THẤP (LOW = bật)
static const uint8_t FLAG_STAIRS_PCA = 0x02;  // cầu thang: app chọn mạch PCA9685 (không có = MCP23017)
// Cầu thang: Entry.on = số bậc, Entry.ch = 0.

enum AckResult : uint8_t {
    ACK_OK = 0,
    ACK_BAD_INDEX = 1,
    ACK_UNSUPPORTED = 2,  // vd: cầu thang chưa có ở bản firmware này
    ACK_STALE_CONFIG = 3, // bảng kênh 2 bên không khớp -> trung tâm gửi lại bảng rồi thử lại
};

enum NodeCmd : uint8_t { NCMD_REBOOT = 1, NCMD_IDENTIFY = 2, NCMD_FACTORY = 3, NCMD_RESYNC = 4 };

#pragma pack(push, 1)
struct LinkHeader {
    uint8_t magic, ver, type, from, to, len;
    uint32_t seq;   // tăng dần, bắt đầu ngẫu nhiên mỗi lần khởi động
    uint32_t time;  // giờ chuẩn (epoch giây), 0 = chưa có giờ
};

struct Entry {          // 1 dòng bảng kênh
    uint8_t ch;         // kênh 1..16 (cầu thang: 0)
    uint8_t act;        // Act
    uint8_t on, off, rest;  // góc servo (độ)
    uint8_t flags;      // FLAG_*
};

struct Table {
    uint32_t rev;       // = CRC32 của các dòng: 2 bên so khớp bảng bằng số này
    uint8_t n;
    Entry e[HG_MAX_DEVICES];
};

struct MsgBeacon { uint8_t wifiCh; uint8_t flags; char fw[12]; };
struct MsgHello { char fw[12]; uint32_t cfgRev; uint32_t uptime; uint8_t reset; };
struct MsgCmd { uint32_t id; uint32_t rev; uint8_t idx; uint8_t on; };
struct MsgAck { uint32_t id; uint8_t idx; uint8_t result; };
struct MsgState { uint32_t id; uint32_t rev; uint8_t idx; uint8_t on; };
struct MsgHeartbeat {
    uint32_t cfgRev;
    uint32_t uptime;    // giây
    int16_t temp10;     // nhiệt độ chip x10
    uint8_t reset;      // lý do khởi động lại lần trước
    int8_t txDbm;       // công suất phát hiện tại
    uint32_t heap;
    uint16_t states;    // bit i = thiết bị thứ i đang bật
    uint8_t linkPct;    // % beacon nhận được trong 30 giây qua (chất lượng sóng)
    uint8_t flags;      // bit0: có PCA9685, bit1: đang quá nóng
    char fw[12];
};
struct MsgNodeCmd { uint8_t cmd; uint8_t arg; };
struct MsgLog { char text[180]; };

// ----- Cầu thang -----
enum StairsEffect : uint8_t { FX_FOLLOW = 0, FX_UP = 1, FX_DOWN = 2, FX_CENTER = 3, FX_ALL = 4, FX_BREATHE = 5 };
struct StairsCfg {          // = STAIRS_DEFAULTS trong app/js/core/stairs.js (giờ tính bằng phút trong ngày)
    uint8_t brightness;     // % khi bật
    uint8_t effect;         // StairsEffect
    uint16_t speed;         // ms giữa 2 bậc
    uint8_t motion;         // tự bật khi có người
    uint16_t holdSec;       // hết người bao lâu thì tắt
    uint16_t timerMin;      // bật bằng tay tự tắt sau (0 = không)
    uint8_t night;
    uint16_t nightFrom, nightTo;
    uint8_t nightLevel;
    uint8_t nightGuide;
    uint8_t ambient;
    uint8_t ambientLevel;
    uint16_t ambientUntil;
    int16_t lat100, lon100; // toạ độ nhà x100 (tính giờ mặt trời lặn cho đèn nền)
    int16_t tzMin;          // múi giờ (phút), VN = 420
};
struct MsgStairsCfg { uint8_t idx; StairsCfg c; uint32_t crc; };  // crc = CRC32 của c
static const uint8_t SI_DRV_PCA = 0x01, SI_DRV_MCP = 0x02, SI_SENS_BOTTOM = 0x04, SI_SENS_TOP = 0x08;
struct MsgStairsInfo { uint8_t idx; uint32_t cfgCrc; uint8_t hw; };  // hw = SI_*: mạch / cảm biến nào đang chạy
enum EventKind : uint8_t { EV_MOTION = 1 };
struct MsgEvent { uint8_t idx; uint8_t kind; uint8_t dir; };  // dir: 0 = đi lên, 1 = đi xuống

// ----- Cảm biến (driver nằm trong hg_sensors.cpp) -----
static const uint8_t HG_MAX_SENSORS = 8;    // tối đa cảm biến trên 1 ESP
enum SensorType : uint8_t {
    SEN_DIGITAL = 1,     // chân vào bật/tắt: PIR, chạm TTP223, nút, công tắc cửa, phao, mưa (D0)...
    SEN_ANALOG = 2,      // chân ADC: độ ẩm đất, quang trở, khí gas MQ, mưa (A0), mực nước...
    SEN_VL53L0X = 3,     // khoảng cách laser (mm), I2C
    SEN_ULTRASONIC = 4,  // HC-SR04 (cm): pin = TRIG, pin2 = ECHO
    SEN_DHT = 5,         // DHT11 / DHT22: nhiệt độ + độ ẩm (mode = 11 hoặc 22)
    SEN_BH1750 = 6,      // ánh sáng (lux), I2C
    SEN_SHT3X = 7,       // nhiệt độ + độ ẩm, I2C
    SEN_AHT = 8,         // AHT10 / AHT20: nhiệt độ + độ ẩm, I2C
    SEN_BME280 = 9,      // BME280 / BMP280: nhiệt độ + (độ ẩm) + áp suất, I2C
    SEN_DS18B20 = 10,    // nhiệt độ dây 1 sợi (1-Wire)
};
// Cờ cảm biến
static const uint8_t SF_INVERT = 0x01;   // đảo giá trị (chân kéo xuống = "có")
static const uint8_t SF_PULLUP = 0x02;   // bật điện trở kéo lên trong chip
static const uint8_t SF_PULLDOWN = 0x04; // bật điện trở kéo xuống trong chip
static const uint8_t SF_PRESS = 0x08;    // kiểu NÚT: báo sự kiện bấm / bấm đúp / giữ thay vì bật-tắt
struct SensorDef {          // 12 byte
    uint8_t type;           // SensorType
    int8_t pin, pin2;       // -1 = không dùng
    uint8_t flags;          // SF_*
    uint8_t addr;           // địa chỉ I2C (0 = mặc định của loại đó)
    uint8_t mode;           // DHT: 11 / 22
    uint16_t a, b;          // digital: a = chống dội (ms). analog: a = số đo ứng với 0%, b = ứng với 100% (a == b: giữ số thô)
    uint16_t period;        // đọc mỗi bao nhiêu ms (0 = mặc định của loại)

};
struct MsgSensorsCfg { uint32_t crc; uint8_t n; SensorDef s[HG_MAX_SENSORS]; };  // crc = CRC32 của n + s[0..n)
enum SensorKind : uint8_t { SK_VALUE = 0, SK_EVENT = 1 };
enum SensorEvent : uint8_t { SE_CLICK = 1, SE_DOUBLE = 2, SE_LONG = 3 };
struct MsgSensor { uint8_t idx; uint8_t kind; uint8_t count; float v[3]; };  // SK_VALUE: count giá trị; SK_EVENT: v[0] = SensorEvent
struct MsgSensorInfo { uint32_t crc; uint8_t ok; };  // ok: bit i = cảm biến i đọc được

/** CRC danh sách cảm biến (chỉ tính n dòng đầu). */
uint32_t sensorsCrc(const MsgSensorsCfg &c);

// ----- OTA -----
static const uint16_t HG_OTA_CHUNK = 200;   // byte dữ liệu mỗi gói
enum OtaResult : uint8_t {
    OTA_OK = 0,
    OTA_RESEND = 1,     // thiếu mẩu: gửi lại từ vị trí "next"
    OTA_ERR_FLASH = 2,  // ghi flash lỗi / file không phải firmware
    OTA_ERR_HASH = 3,   // SHA-256 không khớp: file hỏng -> KHÔNG cài
    OTA_ERR_SIZE = 4,   // file quá lớn cho phân vùng
    OTA_ERR_STATE = 5,  // chưa bắt đầu / sai thứ tự
};
struct MsgOtaBegin { uint32_t size; uint8_t sha[32]; char ver[12]; };
struct MsgOtaData { uint32_t off; uint8_t data[HG_OTA_CHUNK]; };   // độ dài thật = h.len - 4
struct MsgOtaAck { uint8_t stage; uint8_t result; uint32_t next; }; // stage = loại gói đang trả lời
#pragma pack(pop)

static const size_t HG_TAG_LEN = 8;
static const size_t HG_MAX_PAYLOAD = 250 - sizeof(LinkHeader) - HG_TAG_LEN;
static_assert(sizeof(Table) <= HG_MAX_PAYLOAD, "Bảng kênh quá lớn cho 1 gói ESP-NOW");
static_assert(sizeof(MsgLog) <= HG_MAX_PAYLOAD, "Gói log quá lớn");
static_assert(sizeof(MsgOtaData) <= HG_MAX_PAYLOAD, "Mẩu OTA quá lớn");

static_assert(sizeof(MsgStairsCfg) <= HG_MAX_PAYLOAD, "Gói cài đặt cầu thang quá lớn");
static_assert(sizeof(MsgSensorsCfg) <= HG_MAX_PAYLOAD, "Danh sách cảm biến quá lớn");
static_assert(sizeof(SensorDef) == 12, "SensorDef phải đúng 12 byte (2 bên giống nhau)");

/** CRC32 bảng kênh (chỉ tính các dòng đang dùng). */
uint32_t tableCrc(const Table &t);
/** CRC32 của 1 vùng nhớ bất kỳ (cài đặt cầu thang). */
uint32_t crc32Of(const void *data, size_t len);

}  // namespace hg
