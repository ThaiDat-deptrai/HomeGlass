// =============================================================
// HG_SENSORS - đọc cảm biến theo danh sách app gửi xuống (không sửa code)
// -------------------------------------------------------------
// Dùng chung cho ESP phòng (C3) và ESP trung tâm (S3). Mỗi ESP tối đa 8 cảm biến.
// 10 kiểu driver phủ các cảm biến hay dùng (xem SensorType trong hg_msgs.h):
//   digital (PIR, chạm, nút, cửa, phao, mưa...), analog (đất, sáng, gas...),
//   VL53L0X, HC-SR04, DHT11/22, BH1750, SHT3x, AHT10/20, BME280/BMP280, DS18B20.
// - Không chặn vòng lặp lâu: cảm biến chậm (SHT, AHT, DS18B20...) đọc kiểu "ra lệnh rồi lát quay lại lấy".
// - Báo giá trị khi ĐỔI đáng kể + nhắc lại mỗi 60 giây. Nút: báo bấm / bấm đúp / giữ.
// - Cảm biến hỏng / rút dây: chỉ báo 1 lần, cứ 15 giây tự thử lại, không treo ESP.
// =============================================================
#pragma once
#include <Arduino.h>
#include "hg_msgs.h"

namespace hg {

class Sensors {
public:
    /** Có giá trị mới (SK_VALUE, count giá trị) hoặc sự kiện (SK_EVENT, v[0] = SensorEvent). */
    typedef void (*Fn)(uint8_t idx, uint8_t kind, uint8_t count, const float v[3]);
    typedef void (*LogFn)(const String &text);

    void begin(Fn fn, LogFn log) { fn_ = fn; log_ = log; }
    /** Áp danh sách mới. busyPins: bit g = chân GPIO g đang dùng cho servo / relay / cầu thang. */
    void configure(const MsgSensorsCfg &cfg, uint64_t busyPins);
    void loop(uint32_t now);

    uint32_t crc() const { return crc_; }
    uint8_t count() const { return cfg_.n; }
    uint8_t okMask() const;
    /** Giá trị đang có của cảm biến i (false = chưa đọc được). */
    bool value(uint8_t i, float v[3], uint8_t &count) const;
    void printInfo() const;
    static const char *typeName(uint8_t type);

private:
    struct State {
        bool ok = false, warned = false, started = false;
        uint8_t n = 0;              // số giá trị (nhiệt + ẩm = 2)
        float v[3] = {0, 0, 0};     // giá trị đã báo gần nhất
        float raw[3] = {0, 0, 0};   // giá trị vừa đọc (chưa chắc đã báo)
        uint32_t nextAt = 0, sentAt = 0, phaseAt = 0, okAt = 0;
        uint8_t phase = 0;
        // digital
        int8_t level = -1, pend = -1;
        uint32_t pendAt = 0;
        // nút
        bool down = false, longSent = false;
        uint8_t clicks = 0;
        uint32_t downAt = 0, upAt = 0;
        // driver riêng
        void *dev = nullptr;        // VL53L0X
        uint8_t addr = 0;
        uint16_t cal[18] = {0};     // BME280: hệ số hiệu chỉnh
        int16_t calS[12] = {0};
        bool bme = false;           // BME280 (có độ ẩm) hay BMP280
    };

    bool pinOk(int8_t pin, bool needAdc) const;
    void start(uint8_t i, uint32_t now);
    void read(uint8_t i, uint32_t now);
    void report(uint8_t i, uint8_t n, const float v[3], uint32_t now, bool force);
    void fail(uint8_t i, const String &why, uint32_t now);
    void event(uint8_t i, uint8_t ev);
    void digitalLoop(uint8_t i, uint32_t now);
    void stopAll();

    // driver
    bool readDht(const SensorDef &d, float out[2]);
    bool bmeInit(uint8_t i);
    bool bmeRead(uint8_t i, float out[3]);
    bool owReset(int8_t pin);
    void owWrite(int8_t pin, uint8_t b);
    uint8_t owRead(int8_t pin);
    bool i2cWrite(uint8_t addr, const uint8_t *data, uint8_t len);
    bool i2cRead(uint8_t addr, uint8_t *data, uint8_t len);
    bool i2cReadReg(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len);

    MsgSensorsCfg cfg_ = {};
    State st_[HG_MAX_SENSORS];
    uint32_t crc_ = 0;
    uint64_t busy_ = 0;
    bool wire_ = false;
    Fn fn_ = nullptr;
    LogFn log_ = nullptr;
};

}  // namespace hg
