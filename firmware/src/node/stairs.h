// =============================================================
// STAIRS - đèn cầu thang chạy NGAY TRÊN ESP phòng (ESP32-C3)
// -------------------------------------------------------------
// - Làm y hệt app mô phỏng (app/js/core/stairs.js): targetLevels, effectOrder,
//   ban đêm, đèn dẫn đường, đèn nền buổi tối, hiệu ứng thở.
// - Mạch mở rộng: PCA9685 (0x40, chỉnh sáng, ~1 kHz, có gamma) hoặc MCP23017 (0x20, bật/tắt).
// - 2 cảm biến VL53L0X (chân + đầu cầu thang) -> biết người đi lên hay đi xuống.
// - Mất kết nối trung tâm vẫn tự chạy theo cảm biến (cài đặt lưu trong flash).
// - Thiếu mạch / cảm biến lỗi: chỉ báo, không treo; cứ 10-30 giây tự thử lại.
// =============================================================
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <VL53L0X.h>

#include "hg_msgs.h"

namespace hg {

class Stairs {
public:
    typedef void (*StateFn)(bool on);       // tự bật/tắt (cảm biến, hẹn giờ)
    typedef void (*EventFn)(uint8_t dir);   // cảm biến thấy người: 0 = đi lên, 1 = đi xuống
    typedef void (*LogFn)(const String &text);

    void begin(Preferences *prefs, StateFn st, EventFn ev, LogFn log);
    /** Gọi mỗi khi bảng kênh đổi. present = bảng có cầu thang ở dòng idx. */
    void configure(bool present, uint8_t idx, uint8_t steps, bool wantPca);
    /** Cài đặt mới từ trung tâm (đã kiểm CRC). */
    void setCfg(const StairsCfg &c, uint32_t crc);
    /** Bật/tắt bằng tay (app, kịch bản, Telegram). */
    void set(bool on);
    void loop(uint32_t epoch);

    bool active() const { return active_; }
    bool isOn() const { return on_; }
    uint8_t idx() const { return idx_; }
    uint32_t cfgCrc() const { return crc_; }
    uint8_t hw() const;
    void printInfo() const;

private:
    enum Drv : uint8_t { DRV_NONE, DRV_PCA, DRV_MCP };
    struct Sensor {
        VL53L0X dev;
        int8_t xshut;
        uint8_t addr;
        const char *name;
        bool ok = false;
        uint32_t retryAt = 0, pollAt = 0, dataAt = 0, trigAt = 0, nearSince = 0;
        uint16_t base = 0, mm = 0;
        uint8_t nearCnt = 0, farCnt = 0;
        bool trig = false;
    };

    // Phần cứng
    void probeDriver();
    bool i2cOk(uint8_t addr);
    void driverInit();
    void writeOut(const uint16_t duty[]);
    bool sensorInit(Sensor &s);
    void sensorLoop(Sensor &s, bool bottom, uint32_t now);
    void onTrigger(bool bottom, uint32_t now);

    // Logic
    void targetLevels(bool on, uint32_t epoch, float out[]) const;
    void startTransition(bool animate);
    void turn(bool on, bool manual);
    void render(uint32_t now);
    bool dimmable() const { return drv_ == DRV_PCA; }

    Preferences *prefs_ = nullptr;
    StateFn stateFn_ = nullptr;
    EventFn eventFn_ = nullptr;
    LogFn logFn_ = nullptr;

    bool active_ = false;
    uint8_t idx_ = 0, steps_ = 0;
    bool wantPca_ = false;
    Drv drv_ = DRV_NONE;
    uint32_t drvRetryAt = 0;
    uint8_t i2cErrs_ = 0;
    bool drvWarned_ = false, overWarned_ = false;

    StairsCfg cfg_ = {};
    uint32_t crc_ = 0;

    // Trạng thái
    bool on_ = false, manual_ = false;
    uint8_t dir_ = 0;               // hướng đi gần nhất: 0 lên, 1 xuống
    uint32_t offAt_ = 0;            // 0 = không tự tắt
    uint32_t onAt_ = 0;             // lúc bật (cho hiệu ứng thở)
    uint32_t epoch_ = 0;
    uint32_t tickAt_ = 0, renderAt_ = 0;

    float cur_[HG_STAIRS_MAX_STEPS] = {0}, from_[HG_STAIRS_MAX_STEPS] = {0}, to_[HG_STAIRS_MAX_STEPS] = {0};
    uint32_t startAt_[HG_STAIRS_MAX_STEPS] = {0};
    uint16_t written_[HG_STAIRS_MAX_STEPS];
    bool writtenValid_ = false;

    Sensor sBottom_, sTop_;
};

}  // namespace hg
