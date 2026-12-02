#include "stairs.h"

#include <Wire.h>
#include <math.h>
#include <time.h>

namespace hg {

// Giống STAIRS_DEFAULTS trong app/js/core/stairs.js
static const StairsCfg DEFAULTS = {
    80, FX_FOLLOW, 90, 1, 30, 0,           // độ sáng, hiệu ứng, tốc độ, tự bật, giữ 30 giây, không hẹn giờ
    1, 22 * 60, 6 * 60, 15, 1,             // ban đêm 22:00 -> 06:00, 15%, đèn dẫn đường
    0, 8, 23 * 60,                         // đèn nền tắt, 8%, tới 23:00
    1600, 10600, 420                       // giữa Việt Nam, GMT+7
};

static void sanitize(StairsCfg &c) {
    auto mins = [](uint16_t &v, uint16_t def) { if (v >= 1440) v = def; };
    c.brightness = min<uint8_t>(c.brightness, 100);
    if (c.effect > FX_BREATHE) c.effect = FX_FOLLOW;
    c.speed = constrain(c.speed, (uint16_t)10, (uint16_t)2000);
    c.holdSec = constrain(c.holdSec, (uint16_t)5, (uint16_t)3600);
    c.timerMin = min<uint16_t>(c.timerMin, 1440);
    mins(c.nightFrom, DEFAULTS.nightFrom);
    mins(c.nightTo, DEFAULTS.nightTo);
    mins(c.ambientUntil, DEFAULTS.ambientUntil);
    c.nightLevel = min<uint8_t>(c.nightLevel, 100);
    c.ambientLevel = min<uint8_t>(c.ambientLevel, 100);
}

void Stairs::begin(Preferences *prefs, StateFn st, EventFn ev, LogFn log) {
    prefs_ = prefs;
    stateFn_ = st;
    eventFn_ = ev;
    logFn_ = log;
    cfg_ = DEFAULTS;
    crc_ = 0;  // 0 = chưa nhận cài đặt từ trung tâm -> trung tâm sẽ gửi
    if (prefs_->getBytesLength("scfg") == sizeof(StairsCfg)) {
        prefs_->getBytes("scfg", &cfg_, sizeof(StairsCfg));
        sanitize(cfg_);
        crc_ = prefs_->getUInt("scrc", 0);
    }
    sBottom_.xshut = HG_STAIRS_XSHUT_BOTTOM;
    sBottom_.addr = HG_VL53_ADDR_BOTTOM;
    sBottom_.name = "cảm biến DƯỚI (chân cầu thang)";
    sTop_.xshut = HG_STAIRS_XSHUT_TOP;
    sTop_.addr = HG_VL53_ADDR_TOP;
    sTop_.name = "cảm biến TRÊN (đầu cầu thang)";
}

// =============================================================
// Mạch mở rộng
// =============================================================
bool Stairs::i2cOk(uint8_t addr) {
    Wire.beginTransmission(addr);
    return Wire.endTransmission() == 0;
}

void Stairs::probeDriver() {
    Drv first = wantPca_ ? DRV_PCA : DRV_MCP, second = wantPca_ ? DRV_MCP : DRV_PCA;
    auto addrOf = [](Drv d) { return (uint8_t)(d == DRV_PCA ? HG_PCA9685_ADDR : HG_MCP23017_ADDR); };
    drv_ = i2cOk(addrOf(first)) ? first : i2cOk(addrOf(second)) ? second : DRV_NONE;
    if (drv_ == DRV_NONE) {
        drvRetryAt = millis() + 10000;
        if (!drvWarned_) Serial.println("[cầu thang] KHÔNG thấy mạch PCA9685 (0x40) / MCP23017 (0x20) - kiểm tra dây SDA/SCL, nguồn 3V3. Thử lại mỗi 10 giây");
        drvWarned_ = true;
        return;
    }
    drvWarned_ = false;
    i2cErrs_ = 0;
    driverInit();
    Serial.printf("[cầu thang] dùng mạch %s\n", drv_ == DRV_PCA ? "PCA9685 (chỉnh sáng)" : "MCP23017 (bật/tắt)");
    if (drv_ != first && logFn_)
        logFn_(String("Cầu thang: app chọn mạch ") + (wantPca_ ? "PCA9685" : "MCP23017") + " nhưng ESP thấy " +
               (drv_ == DRV_PCA ? "PCA9685" : "MCP23017") + ", đang dùng mạch thấy được. Sửa lại trong app cho khớp");
}

void Stairs::driverInit() {
    auto reg = [](uint8_t addr, uint8_t r, uint8_t v) {
        Wire.beginTransmission(addr);
        Wire.write(r);
        Wire.write(v);
        Wire.endTransmission();
    };
    if (drv_ == DRV_PCA) {
        reg(HG_PCA9685_ADDR, 0x00, 0x10);                    // MODE1: ngủ để đổi tần số
        reg(HG_PCA9685_ADDR, 0xFE, HG_STAIRS_PCA_PRESCALE);  // ~1 kHz cho LED
        reg(HG_PCA9685_ADDR, 0x00, 0x20);                    // thức dậy + tự tăng địa chỉ
        delayMicroseconds(600);
        reg(HG_PCA9685_ADDR, 0x01, 0x04);                    // MODE2: đẩy-kéo
        // Tắt cả 16 cổng (cổng không dùng cũng tắt)
        Wire.beginTransmission(HG_PCA9685_ADDR);
        Wire.write(0xFA);  // ALL_LED: ON=0, OFF=FULL
        Wire.write(0);
        Wire.write(0);
        Wire.write(0);
        Wire.write(0x10);
        Wire.endTransmission();
    } else if (drv_ == DRV_MCP) {
        Wire.beginTransmission(HG_MCP23017_ADDR);
        Wire.write(0x00);  // IODIRA, IODIRB = 0: tất cả là ngõ ra
        Wire.write(0x00);
        Wire.write(0x00);
        Wire.endTransmission();
        Wire.beginTransmission(HG_MCP23017_ADDR);
        Wire.write(0x14);  // OLATA, OLATB = 0: tắt hết
        Wire.write(0x00);
        Wire.write(0x00);
        Wire.endTransmission();
    }
    writtenValid_ = false;
}

void Stairs::writeOut(const uint16_t duty[]) {
    if (drv_ == DRV_NONE) return;
    uint8_t res = 0;
    if (drv_ == DRV_PCA) {
        int lo = -1, hi = -1;
        for (uint8_t i = 0; i < steps_; i++) {
            if (!writtenValid_ || written_[i] != duty[i]) { if (lo < 0) lo = i; hi = i; }
        }
        if (lo < 0) return;
        // Ghi 1 lần cả đoạn bậc bị đổi (tự tăng địa chỉ). Mỗi bậc lệch pha 1 chút -> nguồn đỡ giật.
        Wire.beginTransmission(HG_PCA9685_ADDR);
        Wire.write(0x06 + 4 * lo);
        for (int i = lo; i <= hi; i++) {
            uint16_t on, off;
            if (duty[i] == 0) { on = 0; off = 0x1000; }           // tắt hẳn
            else if (duty[i] >= 4095) { on = 0x1000; off = 0; }   // sáng hẳn
            else { on = (i * 256) & 0x0FFF; off = (on + duty[i]) & 0x0FFF; }
            Wire.write(on & 0xFF);
            Wire.write(on >> 8);
            Wire.write(off & 0xFF);
            Wire.write(off >> 8);
        }
        res = Wire.endTransmission();
    } else {
        uint16_t bits = 0;
        for (uint8_t i = 0; i < steps_; i++) if (duty[i]) bits |= (1u << i);
        uint16_t old = 0;
        for (uint8_t i = 0; i < steps_; i++) if (writtenValid_ && written_[i]) old |= (1u << i);
        if (writtenValid_ && bits == old) return;
        Wire.beginTransmission(HG_MCP23017_ADDR);
        Wire.write(0x14);
        Wire.write(bits & 0xFF);
        Wire.write(bits >> 8);
        res = Wire.endTransmission();
    }
    if (res == 0) {
        memcpy(written_, duty, sizeof(uint16_t) * steps_);
        writtenValid_ = true;
        i2cErrs_ = 0;
    } else if (++i2cErrs_ >= 10) {
        const char *name = drv_ == DRV_PCA ? "PCA9685" : "MCP23017";
        drv_ = DRV_NONE;
        drvRetryAt = millis() + 10000;
        drvWarned_ = true;
        if (logFn_) logFn_(String("Cầu thang: mất liên lạc mạch ") + name + " (dây I2C lỏng / nhiễu?). Tự thử lại mỗi 10 giây");
    }
}

// =============================================================
// Cảm biến VL53L0X
// =============================================================
bool Stairs::sensorInit(Sensor &s) {
    digitalWrite(s.xshut, LOW);   // tắt hẳn -> khi bật lại về địa chỉ gốc 0x29
    delay(2);
    digitalWrite(s.xshut, HIGH);
    delay(5);
    s.dev = VL53L0X();
    s.dev.setTimeout(100);
    s.ok = s.dev.init();
    if (s.ok) {
        s.dev.setAddress(s.addr);
        s.dev.startContinuous(0);
        s.ok = s.dev.last_status == 0;
    }
    s.base = 0;
    s.trig = false;
    s.nearCnt = s.farCnt = 0;
    s.dataAt = millis();
    if (!s.ok) {
        digitalWrite(s.xshut, LOW);  // giữ tắt để không chiếm địa chỉ 0x29 của con kia
        s.retryAt = millis() + 30000;
        Serial.printf("[cầu thang] không thấy %s (XSHUT chân %d). Thử lại mỗi 30 giây\n", s.name, s.xshut);
    } else {
        Serial.printf("[cầu thang] %s OK (địa chỉ 0x%02X)\n", s.name, s.addr);
    }
    return s.ok;
}

void Stairs::sensorLoop(Sensor &s, bool bottom, uint32_t now) {
    if (!s.ok) {
        if ((int32_t)(now - s.retryAt) >= 0 && sensorInit(s) && logFn_) logFn_(String("Cầu thang: ") + s.name + " đã chạy lại");
        return;
    }
    if ((int32_t)(now - s.pollAt) < 25) return;
    s.pollAt = now;
    uint8_t st = s.dev.readReg(0x13);  // RESULT_INTERRUPT_STATUS: có số đo mới chưa?
    bool fresh = s.dev.last_status == 0 && (st & 0x07);
    if (!fresh) {
        if ((int32_t)(now - s.dataAt) > 1000) {
            s.ok = false;
            s.trig = false;
            digitalWrite(s.xshut, LOW);
            s.retryAt = now + 30000;
            if (logFn_) logFn_(String("Cầu thang: ") + s.name + " không trả lời (dây lỏng?). Tạm chỉ dùng cảm biến còn lại, tự thử lại");
        }
        return;
    }
    uint16_t mm = s.dev.readReg16Bit(0x14 + 10);  // RESULT_RANGE_STATUS + 10 = khoảng cách (mm)
    s.dev.writeReg(0x0B, 0x01);                    // SYSTEM_INTERRUPT_CLEAR
    s.dataAt = now;
    uint16_t d = (mm == 0 || mm > 2000) ? 2000 : mm;  // không thấy vật / quá 2 m = "xa"
    s.mm = d;
    if (!s.base) { s.base = d; return; }

    // "Có người" = gần hơn hẳn khoảng cách bình thường (tường / lan can đối diện)
    bool near = d + 120 < s.base && d < (uint32_t)s.base * 7 / 10;
    if (near) {
        s.farCnt = 0;
        if (s.nearCnt < 255) s.nearCnt++;
        if (!s.trig && s.nearCnt >= 2) {   // 2 lần đo liền (~60 ms) cho khỏi nhiễu
            s.trig = true;
            s.nearSince = now;
            onTrigger(bottom, now);
        } else if (s.trig && (int32_t)(now - s.nearSince) > 60000) {
            // Gần suốt 1 phút: chắc có đồ vật mới đặt ở đó -> học lại khoảng cách bình thường
            s.base = d;
            s.trig = false;
            s.nearCnt = 0;
        }
    } else {
        s.nearCnt = 0;
        if (s.trig && ++s.farCnt >= 5) s.trig = false;
        if (!s.trig) s.base = (uint16_t)((int)s.base + ((int)d - (int)s.base) / 16);  // học chậm
    }
}

void Stairs::onTrigger(bool bottom, uint32_t now) {
    Sensor &self = bottom ? sBottom_ : sTop_;
    Sensor &other = bottom ? sTop_ : sBottom_;
    uint8_t dir = bottom ? 0 : 1;  // thấy ở chân -> đang đi lên
    // Người vừa đi từ đầu kia tới (vd đi lên tới đầu trên): không phải lượt đi mới
    bool arriving = other.trigAt && (int32_t)(now - other.trigAt) < 20000 && dir_ != dir;
    self.trigAt = now;
    uint32_t hold = (uint32_t)cfg_.holdSec * 1000;
    if (arriving) {
        other.trigAt = 0;
        self.trigAt = 0;
        if (on_ && !manual_) offAt_ = (now + hold) | 1;
        return;
    }
    dir_ = dir;
    Serial.printf("[cầu thang] có người đi %s\n", dir ? "xuống" : "lên");
    if (eventFn_) eventFn_(dir);
    if (!cfg_.motion) return;
    if (!on_) {
        manual_ = false;
        offAt_ = (now + hold) | 1;
        turn(true, false);
    } else if (!manual_) {
        offAt_ = (now + hold) | 1;
    } else if (offAt_ && (int32_t)(now + hold - offAt_) > 0) {
        offAt_ = (now + hold) | 1;   // bật tay có hẹn giờ: có người thì kéo dài thêm
    }
}

// =============================================================
// Logic (giống app/js/core/stairs.js)
// =============================================================
void Stairs::targetLevels(bool on, uint32_t epoch, float out[]) const {
    const StairsCfg &a = cfg_;
    int m = 0, yday = 1;
    if (epoch) {
        time_t local = (time_t)epoch + a.tzMin * 60;
        struct tm t;
        gmtime_r(&local, &t);
        m = t.tm_hour * 60 + t.tm_min;
        yday = t.tm_yday + 1;
    }
    auto inWin = [&](int from, int to) { return from <= to ? (m >= from && m < to) : (m >= from || m < to); };
    bool night = epoch && a.night && inWin(a.nightFrom, a.nightTo);
    bool ambient = false;
    if (epoch && dimmable() && a.ambient && !night) {
        // Giờ mặt trời lặn (giống app/js/core/sun.js)
        const double RAD = M_PI / 180.0;
        double lat = a.lat100 / 100.0, lon = a.lon100 / 100.0;
        double g = (2 * M_PI / 365.0) * (yday - 1);
        double eqtime = 229.18 * (0.000075 + 0.001868 * cos(g) - 0.032077 * sin(g) - 0.014615 * cos(2 * g) - 0.040849 * sin(2 * g));
        double decl = 0.006918 - 0.399912 * cos(g) + 0.070257 * sin(g) - 0.006758 * cos(2 * g) + 0.000907 * sin(2 * g)
            - 0.002697 * cos(3 * g) + 0.00148 * sin(3 * g);
        double x = cos(90.833 * RAD) / (cos(lat * RAD) * cos(decl)) - tan(lat * RAD) * tan(decl);
        double ha = acos(fmax(-1.0, fmin(1.0, x))) / RAD;
        int sunset = (int)lround(720 - 4 * (lon - ha) - eqtime + a.tzMin);
        ambient = inWin(sunset, a.ambientUntil);
    }
    float maxV = HG_STAIRS_MAX_PCT / 100.0f;
    for (uint8_t i = 0; i < steps_; i++) {
        float v = 0;
        if (on) v = (night ? a.nightLevel : a.brightness) / 100.0f;
        else if (night && a.nightGuide) v = (i == 0 || i == steps_ - 1 || i % 3 == 0) ? a.nightLevel / 200.0f : 0;
        else if (ambient) v = a.ambientLevel / 100.0f;
        if (!dimmable()) v = v > 0 ? 1 : 0;
        out[i] = min(v, maxV);
    }
}

void Stairs::startTransition(bool animate) {
    float t[HG_STAIRS_MAX_STEPS];
    targetLevels(on_, epoch_, t);
    uint32_t now = millis();
    uint8_t fx = cfg_.effect;
    if (fx == FX_FOLLOW) fx = dir_ ? FX_DOWN : FX_UP;
    for (uint8_t i = 0; i < steps_; i++) {
        uint32_t wave = 0;  // đợt thứ mấy (effectOrder trong app)
        if (fx == FX_UP) wave = i;
        else if (fx == FX_DOWN) wave = steps_ - 1 - i;
        else if (fx == FX_CENTER) {
            float mid = (steps_ - 1) / 2.0f;
            wave = (uint32_t)ceilf(fabsf(i - mid)) - (steps_ % 2 == 0 ? 1 : 0);
        }
        from_[i] = cur_[i];
        to_[i] = t[i];
        startAt_[i] = now + (animate ? wave * cfg_.speed : 0);
    }
}

void Stairs::turn(bool on, bool manual) {
    (void)manual;
    on_ = on;
    onAt_ = millis();
    startTransition(true);
}

void Stairs::set(bool on) {
    if (!active_) return;
    manual_ = on;
    offAt_ = on && cfg_.timerMin ? (millis() + (uint32_t)cfg_.timerMin * 60000) | 1 : 0;
    if (on != on_) turn(on, true);
}

void Stairs::setCfg(const StairsCfg &c, uint32_t crc) {
    StairsCfg n = c;
    sanitize(n);
    bool changed = memcmp(&n, &cfg_, sizeof(n)) || crc != crc_;
    cfg_ = n;
    crc_ = crc;
    if (changed) {
        prefs_->putBytes("scfg", &cfg_, sizeof(cfg_));
        prefs_->putUInt("scrc", crc_);
        Serial.printf("[cầu thang] cài đặt mới: sáng %u%%, hiệu ứng %u, %u ms/bậc, tự bật %s\n", cfg_.brightness, cfg_.effect, cfg_.speed, cfg_.motion ? "có" : "không");
    }
    if (active_) startTransition(false);
}

void Stairs::configure(bool present, uint8_t idx, uint8_t steps, bool wantPca) {
    if (!present) {
        if (active_) {
            uint16_t zero[HG_STAIRS_MAX_STEPS] = {0};
            writtenValid_ = false;
            writeOut(zero);
            active_ = false;
            on_ = false;
            Serial.println("[cầu thang] bảng kênh không còn cầu thang: đã tắt hết");
        }
        return;
    }
    if (steps > HG_STAIRS_MAX_STEPS && logFn_)
        logFn_("Cầu thang có " + String(steps) + " bậc nhưng 1 ESP chỉ điều khiển tối đa " + String(HG_STAIRS_MAX_STEPS) + " bậc: các bậc thừa không sáng");
    steps = constrain(steps, (uint8_t)1, (uint8_t)HG_STAIRS_MAX_STEPS);
    bool first = !active_;
    bool drvChanged = wantPca != wantPca_;
    active_ = true;
    idx_ = idx;
    steps_ = steps;
    wantPca_ = wantPca;
    if (first) {
        Wire.setClock(HG_STAIRS_I2C_HZ);
        Wire.setTimeOut(20);  // dây lỏng: lệnh I2C bỏ sau 20 ms, không treo
        pinMode(sBottom_.xshut, OUTPUT);
        pinMode(sTop_.xshut, OUTPUT);
        digitalWrite(sBottom_.xshut, LOW);
        digitalWrite(sTop_.xshut, LOW);
        delay(10);
        probeDriver();
        sensorInit(sBottom_);
        sensorInit(sTop_);
        if (!sBottom_.ok && !sTop_.ok) Serial.println("[cầu thang] chưa có cảm biến nào: vẫn bật/tắt được bằng app");
    } else if (drvChanged || drv_ == DRV_NONE) {
        probeDriver();
    }
    for (uint8_t i = 0; i < HG_STAIRS_MAX_STEPS; i++) cur_[i] = from_[i] = to_[i] = 0;
    writtenValid_ = false;
    if (drv_ != DRV_NONE) driverInit();  // số bậc đổi: tắt hết rồi vẽ lại
    startTransition(false);
    Serial.printf("[cầu thang] %u bậc, dòng %u trong bảng kênh\n", steps_, idx_);
}

uint8_t Stairs::hw() const {
    return (drv_ == DRV_PCA ? SI_DRV_PCA : 0) | (drv_ == DRV_MCP ? SI_DRV_MCP : 0) |
           (sBottom_.ok ? SI_SENS_BOTTOM : 0) | (sTop_.ok ? SI_SENS_TOP : 0);
}

void Stairs::render(uint32_t now) {
    uint16_t duty[HG_STAIRS_MAX_STEPS] = {0};
    bool breathe = on_ && dimmable() && cfg_.effect == FX_BREATHE;
    float f = 1;
    if (breathe) {  // giống CSS stair-breathe: 35% -> 100% -> 35% trong 3,2 giây
        float ph = ((now - onAt_) % 3200) / 3200.0f;
        f = 0.35f + 0.65f * (1 - cosf(2 * (float)M_PI * ph)) / 2;
    }
    uint32_t sumMa = 0;
    uint8_t onCount = 0;
    for (uint8_t i = 0; i < steps_; i++) {
        int32_t el = (int32_t)(now - startAt_[i]);
        if (el >= 0) {
            float p = dimmable() ? min(1.0f, el / (float)HG_STAIRS_FADE_MS) : 1.0f;
            cur_[i] = from_[i] + (to_[i] - from_[i]) * p;
        }
        float lv = constrain(cur_[i] * f, 0.0f, 1.0f);
        duty[i] = dimmable() ? (uint16_t)lroundf(powf(lv, HG_STAIRS_GAMMA) * 4095) : (lv > 0.5f ? 4095 : 0);
        sumMa += (uint32_t)duty[i] * HG_STAIRS_STEP_MA / 4095;
        if (duty[i]) onCount++;
    }
    // Giới hạn dòng cho vừa nguồn
    if (sumMa > HG_STAIRS_BUDGET_MA) {
        if (dimmable()) {
            for (uint8_t i = 0; i < steps_; i++) duty[i] = (uint16_t)((uint32_t)duty[i] * HG_STAIRS_BUDGET_MA / sumMa);
        } else if (!overWarned_) {
            overWarned_ = true;
            if (logFn_) logFn_("Cầu thang: " + String(onCount) + " bậc sáng cùng lúc ≈ " + String(sumMa / 1000.0f, 1) +
                               " A, vượt mức cho phép " + String(HG_STAIRS_BUDGET_MA / 1000.0f, 1) + " A. MCP23017 không giảm sáng được: kiểm tra nguồn 12V");
        }
    } else {
        overWarned_ = false;
    }
    writeOut(duty);
}

void Stairs::loop(uint32_t epoch) {
    if (!active_) return;
    uint32_t now = millis();
    if (drv_ == DRV_NONE && (int32_t)(now - drvRetryAt) >= 0) {
        probeDriver();
        if (drv_ != DRV_NONE && logFn_) logFn_("Cầu thang: đã thấy lại mạch điều khiển");
    }
    sensorLoop(sBottom_, true, now);
    sensorLoop(sTop_, false, now);

    // Còn người đứng trước cảm biến: chưa tắt
    if (on_ && !manual_ && (sBottom_.trig || sTop_.trig)) offAt_ = (now + (uint32_t)cfg_.holdSec * 1000) | 1;
    if (on_ && offAt_ && (int32_t)(now - offAt_) >= 0) {
        offAt_ = 0;
        manual_ = false;
        turn(false, false);
        Serial.println("[cầu thang] hết giờ / hết người -> tắt");
        if (stateFn_) stateFn_(false);
    }

    // Mỗi giây: giờ thay đổi (vào ban đêm, đèn nền...) -> sáng dịu sang mức mới
    if ((int32_t)(now - tickAt_) >= 1000) {
        tickAt_ = now;
        epoch_ = epoch;
        bool idle = true;
        for (uint8_t i = 0; i < steps_; i++) if ((int32_t)(now - startAt_[i]) < (int32_t)HG_STAIRS_FADE_MS) idle = false;
        if (idle) {
            float t[HG_STAIRS_MAX_STEPS];
            targetLevels(on_, epoch_, t);
            for (uint8_t i = 0; i < steps_; i++) {
                if (fabsf(t[i] - to_[i]) > 0.001f) { startTransition(false); break; }
            }
        }
    }
    if ((int32_t)(now - renderAt_) >= 20) {
        renderAt_ = now;
        render(now);
    }
}

void Stairs::printInfo() const {
    if (!active_) return;
    Serial.printf("  Cầu thang: %u bậc | mạch %s | %s%s | hướng gần nhất: %s | cài đặt CRC %08X%s\n", steps_,
        drv_ == DRV_PCA ? "PCA9685" : drv_ == DRV_MCP ? "MCP23017" : "KHÔNG THẤY", on_ ? "BẬT" : "tắt",
        manual_ ? " (bằng tay)" : "", dir_ ? "xuống" : "lên", (unsigned)crc_, crc_ ? "" : " (mặc định, chưa nhận từ trung tâm)");
    const Sensor *ss[2] = {&sBottom_, &sTop_};
    for (const Sensor *s : ss) {
        if (s->ok) Serial.printf("  %s: %u mm (bình thường %u mm)%s\n", s->name, s->mm, s->base, s->trig ? " <- CÓ NGƯỜI" : "");
        else Serial.printf("  %s: không chạy\n", s->name);
    }
}

}  // namespace hg
