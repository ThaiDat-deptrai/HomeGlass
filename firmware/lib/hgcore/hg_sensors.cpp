#include "hg_sensors.h"

#include <VL53L0X.h>
#include <Wire.h>
#include <math.h>

#include "hg_config.h"

namespace hg {

static const uint32_t RESEND_MS = 60000;   // nhắc lại giá trị mỗi 60 giây (dù không đổi)
static const uint32_t RETRY_MS = 15000;    // cảm biến lỗi: thử lại sau 15 giây
static const uint32_t LONG_MS = 700;       // nút: giữ lâu hơn = "giữ"
static const uint32_t DOUBLE_MS = 300;     // nút: 2 lần bấm cách nhau ít hơn = "bấm đúp"

static portMUX_TYPE senMux = portMUX_INITIALIZER_UNLOCKED;

static bool isI2c(uint8_t t) {
    return t == SEN_VL53L0X || t == SEN_BH1750 || t == SEN_SHT3X || t == SEN_AHT || t == SEN_BME280;
}

static uint16_t defaultPeriod(uint8_t t) {
    switch (t) {
        case SEN_ANALOG: return 500;
        case SEN_ULTRASONIC: return 250;
        case SEN_VL53L0X: return 120;
        case SEN_DHT: return 2500;
        case SEN_BH1750: return 1000;
        default: return 2000;
    }
}

static uint8_t defaultAddr(uint8_t t) {
    switch (t) {
        case SEN_VL53L0X: return 0x29;
        case SEN_BH1750: return 0x23;
        case SEN_SHT3X: return 0x44;
        case SEN_AHT: return 0x38;
        case SEN_BME280: return 0x76;
        default: return 0;
    }
}

/** Đổi bao nhiêu mới đáng báo (tránh dội tin lên trung tâm / máy chủ). */
static float minChange(const SensorDef &d, uint8_t k, float v) {
    switch (d.type) {
        case SEN_ANALOG: return d.a == d.b ? 30 : 2;
        case SEN_ULTRASONIC: return 2;
        case SEN_VL53L0X: return 30;
        case SEN_BH1750: return fmaxf(5, fabsf(v) * 0.1f);
        case SEN_DS18B20: return 0.25f;
        case SEN_DHT:
        case SEN_SHT3X:
        case SEN_AHT:
        case SEN_BME280: return k == 0 ? 0.3f : k == 1 ? 2 : 0.5f;  // nhiệt / ẩm / áp suất
        default: return 0.5f;
    }
}

const char *Sensors::typeName(uint8_t t) {
    switch (t) {
        case SEN_DIGITAL: return "digital";
        case SEN_ANALOG: return "analog";
        case SEN_VL53L0X: return "VL53L0X";
        case SEN_ULTRASONIC: return "HC-SR04";
        case SEN_DHT: return "DHT";
        case SEN_BH1750: return "BH1750";
        case SEN_SHT3X: return "SHT3x";
        case SEN_AHT: return "AHT";
        case SEN_BME280: return "BME280";
        case SEN_DS18B20: return "DS18B20";
        default: return "?";
    }
}

// =============================================================
// Cấu hình
// =============================================================
bool Sensors::pinOk(int8_t pin, bool needAdc) const {
    if (pin < 0) return false;
    if (busy_ & (1ULL << pin)) return false;
    if (pin == HG_I2C_SDA || pin == HG_I2C_SCL || pin == HG_LED_PIN || pin == HG_BUTTON_PIN) return false;
#if defined(CONFIG_IDF_TARGET_ESP32C3)
    if (pin == 2 || pin == 8 || pin == 9 || pin > 21 || (pin >= 11 && pin <= 17) || pin == 18 || pin == 19) return false;
    if (needAdc && pin > 4) return false;   // C3: chỉ GPIO0-4 đọc được analog
#else
    if (pin == 0 || pin == 3 || pin == 45 || pin == 46 || pin == 19 || pin == 20 || (pin >= 26 && pin <= 37) || pin > 48) return false;
    if (needAdc && (pin < 1 || pin > 10)) return false;   // S3: ADC1 = GPIO1-10 (ADC2 không dùng được khi có WiFi)
#endif
    return true;
}

void Sensors::stopAll() {
    for (uint8_t i = 0; i < HG_MAX_SENSORS; i++) {
        if (st_[i].dev) delete (VL53L0X *)st_[i].dev;
        st_[i] = State();
    }
}

void Sensors::configure(const MsgSensorsCfg &cfg, uint64_t busyPins) {
    uint32_t c = sensorsCrc(cfg);
    if (c == crc_ && busyPins == busy_) return;
    stopAll();
    cfg_ = cfg;
    cfg_.n = min<uint8_t>(cfg.n, HG_MAX_SENSORS);
    crc_ = c;
    busy_ = busyPins;
    uint32_t now = millis();
    uint8_t vl53 = 0, vl53NoXshut = 0;
    for (uint8_t i = 0; i < cfg_.n; i++) {
        const SensorDef &d = cfg_.s[i];
        if (isI2c(d.type) && !wire_) {
            Wire.begin(HG_I2C_SDA, HG_I2C_SCL);
            wire_ = true;
        }
        if (d.type == SEN_VL53L0X) { vl53++; if (d.pin < 0) vl53NoXshut++; }
        st_[i].nextAt = now + 200 + i * 37;  // lệch nhau, không đọc dồn 1 lúc
    }
    if (vl53NoXshut && vl53 > 1 && log_) log_("Có " + String(vl53) + " cảm biến VL53L0X: con nào cũng phải nối chân XSHUT (trùng địa chỉ I2C 0x29)");
}

// =============================================================
// Báo giá trị
// =============================================================
void Sensors::report(uint8_t i, uint8_t n, const float v[3], uint32_t now, bool force) {
    State &s = st_[i];
    const SensorDef &d = cfg_.s[i];
    s.okAt = now;
    if (!s.ok) {
        s.ok = true;
        if (s.warned && log_) log_(String("Cảm biến ") + typeName(d.type) + " #" + String(i + 1) + " đã đọc lại được");
        s.warned = false;
        force = true;
    }
    for (uint8_t k = 0; k < n; k++) s.raw[k] = v[k];
    bool changed = force || n != s.n || now - s.sentAt >= RESEND_MS;
    for (uint8_t k = 0; k < n && !changed; k++) {
        bool a = isnan(v[k]), b = isnan(s.v[k]);
        if (a != b || (!a && fabsf(v[k] - s.v[k]) >= minChange(d, k, v[k]))) changed = true;
    }
    if (!changed) return;
    // Cảm biến đọc nhanh (khoảng cách, analog): tối đa 4 lần / giây
    if (!force && n == s.n && now - s.sentAt < 250 && now - s.sentAt < RESEND_MS) return;
    s.n = n;
    for (uint8_t k = 0; k < 3; k++) s.v[k] = k < n ? v[k] : 0;
    s.sentAt = now;
    if (fn_) fn_(i, SK_VALUE, n, s.v);
}

void Sensors::fail(uint8_t i, const String &why, uint32_t now) {
    State &s = st_[i];
    s.started = false;
    s.phase = 0;
    s.nextAt = now + RETRY_MS;
    if (s.dev) { delete (VL53L0X *)s.dev; s.dev = nullptr; }
    if (s.ok || !s.warned) {
        s.ok = false;
        s.warned = true;
        if (log_) log_(String("Cảm biến ") + typeName(cfg_.s[i].type) + " #" + String(i + 1) + ": " + why + " (tự thử lại sau 15 giây)");
    }
}

void Sensors::event(uint8_t i, uint8_t ev) {
    float v[3] = {(float)ev, 0, 0};
    st_[i].okAt = millis();
    st_[i].ok = true;
    if (fn_) fn_(i, SK_EVENT, 1, v);
}

uint8_t Sensors::okMask() const {
    uint8_t m = 0;
    for (uint8_t i = 0; i < cfg_.n; i++) if (st_[i].ok) m |= (1 << i);
    return m;
}

bool Sensors::value(uint8_t i, float v[3], uint8_t &count) const {
    if (i >= cfg_.n || !st_[i].ok) return false;
    count = st_[i].n;
    for (uint8_t k = 0; k < 3; k++) v[k] = st_[i].v[k];
    return true;
}

void Sensors::printInfo() const {
    if (!cfg_.n) return;
    Serial.printf("  Cảm biến (%u):\n", cfg_.n);
    for (uint8_t i = 0; i < cfg_.n; i++) {
        const SensorDef &d = cfg_.s[i];
        const State &s = st_[i];
        Serial.printf("   %u. %s chân %d/%d: %s", i + 1, typeName(d.type), d.pin, d.pin2, s.ok ? "OK" : "chưa đọc được");
        for (uint8_t k = 0; k < s.n; k++) Serial.printf(" %.2f", s.v[k]);
        Serial.println();
    }
}

// =============================================================
// Vòng lặp
// =============================================================
void Sensors::loop(uint32_t now) {
    for (uint8_t i = 0; i < cfg_.n; i++) {
        const SensorDef &d = cfg_.s[i];
        if (d.type == SEN_DIGITAL) { digitalLoop(i, now); continue; }
        State &s = st_[i];
        if ((int32_t)(now - s.nextAt) < 0) continue;
        if (!s.started) { start(i, now); continue; }
        read(i, now);
    }
}

// ----- Digital: mức (có người / cửa mở...) hoặc nút (bấm / bấm đúp / giữ) -----
void Sensors::digitalLoop(uint8_t i, uint32_t now) {
    State &s = st_[i];
    const SensorDef &d = cfg_.s[i];
    if (!s.started) {
        if ((int32_t)(now - s.nextAt) < 0) return;
        if (!pinOk(d.pin, false)) return fail(i, "chân GPIO" + String(d.pin) + " không dùng được (trùng thiết bị khác / chân khởi động)", now);
        pinMode(d.pin, (d.flags & SF_PULLUP) ? INPUT_PULLUP : (d.flags & SF_PULLDOWN) ? INPUT_PULLDOWN : INPUT);
        s.started = true;
        s.level = -1;
        return;
    }
    int lv = digitalRead(d.pin) == HIGH ? 1 : 0;
    if (d.flags & SF_INVERT) lv = !lv;
    uint16_t debounce = d.a ? d.a : 40;
    if (lv != s.pend) { s.pend = lv; s.pendAt = now; }
    bool stable = now - s.pendAt >= debounce;

    if (!(d.flags & SF_PRESS)) {
        if (stable && s.pend != s.level) {
            s.level = s.pend;
            float v[3] = {(float)s.level, 0, 0};
            report(i, 1, v, now, true);
        } else if (s.level >= 0 && now - s.sentAt >= RESEND_MS) {
            float v[3] = {(float)s.level, 0, 0};
            report(i, 1, v, now, true);
        }
        return;
    }
    // Nút
    if (s.level < 0) { if (stable) { s.level = s.pend; s.ok = true; } return; }
    if (stable && s.pend != s.level) {
        s.level = s.pend;
        if (s.level) { s.down = true; s.downAt = now; s.longSent = false; }
        else if (s.down) {
            s.down = false;
            if (!s.longSent) { s.clicks++; s.upAt = now; }
        }
    }
    if (s.down && !s.longSent && now - s.downAt >= LONG_MS) {
        s.longSent = true;
        s.clicks = 0;
        event(i, SE_LONG);
    }
    if (!s.down && s.clicks && now - s.upAt >= DOUBLE_MS) {
        event(i, s.clicks >= 2 ? SE_DOUBLE : SE_CLICK);
        s.clicks = 0;
    }
}

// ----- Khởi động từng loại -----
void Sensors::start(uint8_t i, uint32_t now) {
    State &s = st_[i];
    const SensorDef &d = cfg_.s[i];
    s.addr = d.addr ? d.addr : defaultAddr(d.type);
    s.phase = 0;
    switch (d.type) {
        case SEN_ANALOG:
            if (!pinOk(d.pin, true)) return fail(i, "chân GPIO" + String(d.pin) + " không đọc được analog", now);
            pinMode(d.pin, INPUT);
            analogReadResolution(12);
            break;
        case SEN_ULTRASONIC:
            if (!pinOk(d.pin, false) || !pinOk(d.pin2, false) || d.pin == d.pin2) return fail(i, "cần 2 chân TRIG / ECHO khác nhau, chưa dùng", now);
            pinMode(d.pin, OUTPUT);
            digitalWrite(d.pin, LOW);
            pinMode(d.pin2, INPUT);
            break;
        case SEN_DHT:
        case SEN_DS18B20:
            if (!pinOk(d.pin, false)) return fail(i, "chân GPIO" + String(d.pin) + " không dùng được", now);
            pinMode(d.pin, INPUT_PULLUP);
            if (d.type == SEN_DS18B20 && !owReset(d.pin)) return fail(i, "không thấy DS18B20 (thiếu điện trở 4,7k kéo lên?)", now);
            break;
        case SEN_VL53L0X: {
            if (d.pin >= 0) {
                if (!pinOk(d.pin, false)) return fail(i, "chân XSHUT GPIO" + String(d.pin) + " không dùng được", now);
                pinMode(d.pin, OUTPUT);
                digitalWrite(d.pin, LOW);
                delay(5);
                digitalWrite(d.pin, HIGH);
                delay(5);
            }
            VL53L0X *v = new VL53L0X();
            v->setBus(&Wire);
            v->setTimeout(60);
            if (!v->init()) { delete v; return fail(i, "không thấy VL53L0X trên I2C", now); }
            if (d.pin >= 0) v->setAddress(d.addr ? d.addr : 0x32 + i);
            v->startContinuous(100);
            s.dev = v;
            break;
        }
        case SEN_BH1750: {
            uint8_t on[] = {0x01}, mode[] = {0x10};  // bật + đo liên tục độ phân giải cao
            if (!i2cWrite(s.addr, on, 1) || !i2cWrite(s.addr, mode, 1)) return fail(i, "không thấy BH1750 ở địa chỉ 0x" + String(s.addr, HEX), now);
            break;
        }
        case SEN_SHT3X: {
            uint8_t reset[] = {0x30, 0xA2};
            if (!i2cWrite(s.addr, reset, 2)) return fail(i, "không thấy SHT3x ở địa chỉ 0x" + String(s.addr, HEX), now);
            break;
        }
        case SEN_AHT: {
            uint8_t st = 0;
            if (!i2cRead(s.addr, &st, 1)) return fail(i, "không thấy AHT10/20 ở địa chỉ 0x38", now);
            if (!(st & 0x08)) {  // chưa hiệu chỉnh: gửi lệnh khởi tạo (AHT20 0xBE, AHT10 0xE1)
                uint8_t i20[] = {0xBE, 0x08, 0x00}, i10[] = {0xE1, 0x08, 0x00};
                if (!i2cWrite(s.addr, i20, 3)) i2cWrite(s.addr, i10, 3);
                delay(10);
            }
            break;
        }
        case SEN_BME280:
            if (!bmeInit(i)) return fail(i, "không thấy BME280 / BMP280 ở địa chỉ 0x" + String(s.addr, HEX), now);
            break;
        default:
            return fail(i, "loại cảm biến lạ (cần cập nhật firmware?)", now);
    }
    s.started = true;
    s.nextAt = now + 50;
}

// ----- Đọc từng loại -----
void Sensors::read(uint8_t i, uint32_t now) {
    State &s = st_[i];
    const SensorDef &d = cfg_.s[i];
    uint16_t period = d.period ? d.period : defaultPeriod(d.type);
    float v[3] = {0, 0, 0};
    switch (d.type) {
        case SEN_ANALOG: {
            uint32_t sum = 0;
            for (int k = 0; k < 8; k++) sum += analogRead(d.pin);
            float raw = sum / 8.0f;
            // Lọc nhiễu: trung bình trượt
            raw = s.phase ? s.raw[1] * 0.6f + raw * 0.4f : raw;
            s.raw[1] = raw;
            s.phase = 1;
            if (d.a != d.b) v[0] = constrain((raw - d.a) * 100.0f / ((float)d.b - d.a), 0.0f, 100.0f);
            else v[0] = raw;
            float keep = s.raw[1];
            report(i, 1, v, now, false);
            s.raw[1] = keep;
            break;
        }
        case SEN_ULTRASONIC: {
            digitalWrite(d.pin, HIGH);
            delayMicroseconds(10);
            digitalWrite(d.pin, LOW);
            unsigned long us = pulseIn(d.pin2, HIGH, 25000);  // tối đa ~4 m
            if (!us) {
                if (++s.phase >= 20) { s.phase = 0; fail(i, "HC-SR04 không trả lời (kiểm tra dây TRIG/ECHO, nguồn 5V)", now); return; }
                break;
            }
            s.phase = 0;
            v[0] = us / 58.0f;
            report(i, 1, v, now, false);
            break;
        }
        case SEN_VL53L0X: {
            VL53L0X *dev = (VL53L0X *)s.dev;
            uint16_t mm = dev->readRangeContinuousMillimeters();
            if (dev->timeoutOccurred()) { fail(i, "VL53L0X không trả lời", now); return; }
            v[0] = mm >= 8000 ? 2000 : mm;  // ngoài tầm đo -> coi như xa 2 m
            report(i, 1, v, now, false);
            break;
        }
        case SEN_DHT: {
            float out[2];
            if (!readDht(d, out)) {
                if (++s.phase >= 4) { s.phase = 0; fail(i, "DHT không trả lời / sai tổng kiểm tra (kiểm tra dây DATA, điện trở kéo lên)", now); return; }
                break;
            }
            s.phase = 0;
            v[0] = out[0];
            v[1] = out[1];
            report(i, 2, v, now, false);
            break;
        }
        case SEN_BH1750: {
            uint8_t b[2];
            if (!i2cRead(s.addr, b, 2)) { fail(i, "BH1750 không trả lời", now); return; }
            v[0] = ((b[0] << 8) | b[1]) / 1.2f;
            report(i, 1, v, now, false);
            break;
        }
        case SEN_SHT3X: {
            if (s.phase == 0) {
                uint8_t cmd[] = {0x24, 0x00};  // đo 1 lần, độ chính xác cao
                if (!i2cWrite(s.addr, cmd, 2)) { fail(i, "SHT3x không trả lời", now); return; }
                s.phase = 1;
                s.nextAt = now + 20;
                return;
            }
            uint8_t b[6];
            s.phase = 0;
            if (!i2cRead(s.addr, b, 6)) { fail(i, "SHT3x không trả lời", now); return; }
            v[0] = -45 + 175.0f * ((b[0] << 8) | b[1]) / 65535.0f;
            v[1] = 100.0f * ((b[3] << 8) | b[4]) / 65535.0f;
            report(i, 2, v, now, false);
            break;
        }
        case SEN_AHT: {
            if (s.phase == 0) {
                uint8_t cmd[] = {0xAC, 0x33, 0x00};
                if (!i2cWrite(s.addr, cmd, 3)) { fail(i, "AHT không trả lời", now); return; }
                s.phase = 1;
                s.nextAt = now + 85;
                return;
            }
            uint8_t b[6];
            s.phase = 0;
            if (!i2cRead(s.addr, b, 6)) { fail(i, "AHT không trả lời", now); return; }
            if (b[0] & 0x80) { s.nextAt = now + 30; s.phase = 1; return; }  // đang đo dở
            uint32_t h = ((uint32_t)b[1] << 12) | ((uint32_t)b[2] << 4) | (b[3] >> 4);
            uint32_t t = (((uint32_t)b[3] & 0x0F) << 16) | ((uint32_t)b[4] << 8) | b[5];
            v[0] = t * 200.0f / 1048576.0f - 50;
            v[1] = h * 100.0f / 1048576.0f;
            report(i, 2, v, now, false);
            break;
        }
        case SEN_BME280: {
            float out[3];
            if (!bmeRead(i, out)) { fail(i, "BME280 không trả lời", now); return; }
            report(i, 3, out, now, false);
            break;
        }
        case SEN_DS18B20: {
            if (s.phase == 0) {
                if (!owReset(d.pin)) { fail(i, "DS18B20 không trả lời", now); return; }
                owWrite(d.pin, 0xCC);  // gọi chung (chỉ 1 cảm biến trên dây)
                owWrite(d.pin, 0x44);  // bắt đầu đo
                s.phase = 1;
                s.nextAt = now + 760;
                return;
            }
            s.phase = 0;
            if (!owReset(d.pin)) { fail(i, "DS18B20 không trả lời", now); return; }
            owWrite(d.pin, 0xCC);
            owWrite(d.pin, 0xBE);
            uint8_t b[9];
            for (int k = 0; k < 9; k++) b[k] = owRead(d.pin);
            uint8_t crc = 0;  // CRC8 Dallas
            for (int k = 0; k < 8; k++) {
                uint8_t x = b[k];
                for (int j = 0; j < 8; j++) {
                    uint8_t mix = (crc ^ x) & 1;
                    crc >>= 1;
                    if (mix) crc ^= 0x8C;
                    x >>= 1;
                }
            }
            if (crc != b[8] || (b[0] == 0xFF && b[1] == 0xFF)) { fail(i, "DS18B20 trả dữ liệu hỏng (dây dài / thiếu điện trở kéo lên?)", now); return; }
            v[0] = (int16_t)((b[1] << 8) | b[0]) / 16.0f;
            if (v[0] == 85.0f) break;  // giá trị bật nguồn, chưa đo xong
            report(i, 1, v, now, false);
            break;
        }
    }
    s.nextAt = now + period;
}

// =============================================================
// Driver DHT11 / DHT22 (tự đọc, không cần thư viện)
// =============================================================
static int32_t waitLevel(int8_t pin, int level, uint32_t timeoutUs) {
    uint32_t t0 = micros();
    while (digitalRead(pin) != level) {
        if (micros() - t0 > timeoutUs) return -1;
    }
    return (int32_t)(micros() - t0);
}

bool Sensors::readDht(const SensorDef &d, float out[2]) {
    bool dht11 = d.mode == 11;
    pinMode(d.pin, OUTPUT);
    digitalWrite(d.pin, LOW);
    delay(dht11 ? 20 : 2);
    uint8_t b[5] = {0};
    bool ok = true;
    portENTER_CRITICAL(&senMux);
    pinMode(d.pin, INPUT_PULLUP);
    if (waitLevel(d.pin, LOW, 100) < 0 || waitLevel(d.pin, HIGH, 100) < 0 || waitLevel(d.pin, LOW, 100) < 0) ok = false;
    for (int k = 0; k < 40 && ok; k++) {
        if (waitLevel(d.pin, HIGH, 80) < 0) { ok = false; break; }
        int32_t t = waitLevel(d.pin, LOW, 100);
        if (t < 0) { ok = false; break; }
        b[k / 8] = (b[k / 8] << 1) | (t > 40 ? 1 : 0);
    }
    portEXIT_CRITICAL(&senMux);
    if (!ok || (uint8_t)(b[0] + b[1] + b[2] + b[3]) != b[4]) return false;
    if (dht11) {
        out[1] = b[0] + b[1] / 10.0f;
        out[0] = b[2] + (b[3] & 0x7F) / 10.0f;
        if (b[3] & 0x80) out[0] = -out[0];
    } else {
        out[1] = ((b[0] << 8) | b[1]) / 10.0f;
        out[0] = (((b[2] & 0x7F) << 8) | b[3]) / 10.0f;
        if (b[2] & 0x80) out[0] = -out[0];
    }
    return out[1] >= 0 && out[1] <= 100 && out[0] > -40 && out[0] < 85;
}

// =============================================================
// Driver 1-Wire (DS18B20)
// =============================================================
bool Sensors::owReset(int8_t pin) {
    portENTER_CRITICAL(&senMux);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
    portEXIT_CRITICAL(&senMux);
    delayMicroseconds(480);
    portENTER_CRITICAL(&senMux);
    pinMode(pin, INPUT_PULLUP);
    delayMicroseconds(70);
    bool present = digitalRead(pin) == LOW;
    portEXIT_CRITICAL(&senMux);
    delayMicroseconds(410);
    return present;
}

void Sensors::owWrite(int8_t pin, uint8_t v) {
    for (int k = 0; k < 8; k++) {
        portENTER_CRITICAL(&senMux);
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
        if (v & 1) {
            delayMicroseconds(6);
            pinMode(pin, INPUT_PULLUP);
            delayMicroseconds(64);
        } else {
            delayMicroseconds(60);
            pinMode(pin, INPUT_PULLUP);
            delayMicroseconds(10);
        }
        portEXIT_CRITICAL(&senMux);
        v >>= 1;
    }
}

uint8_t Sensors::owRead(int8_t pin) {
    uint8_t v = 0;
    for (int k = 0; k < 8; k++) {
        portENTER_CRITICAL(&senMux);
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
        delayMicroseconds(3);
        pinMode(pin, INPUT_PULLUP);
        delayMicroseconds(10);
        if (digitalRead(pin)) v |= (1 << k);
        portEXIT_CRITICAL(&senMux);
        delayMicroseconds(53);
    }
    return v;
}

// =============================================================
// I2C + BME280 / BMP280
// =============================================================
bool Sensors::i2cWrite(uint8_t addr, const uint8_t *data, uint8_t len) {
    Wire.beginTransmission(addr);
    Wire.write(data, len);
    return Wire.endTransmission() == 0;
}

bool Sensors::i2cRead(uint8_t addr, uint8_t *data, uint8_t len) {
    if (Wire.requestFrom((int)addr, (int)len) != len) return false;
    for (uint8_t k = 0; k < len; k++) data[k] = Wire.read();
    return true;
}

bool Sensors::i2cReadReg(uint8_t addr, uint8_t reg, uint8_t *data, uint8_t len) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    return i2cRead(addr, data, len);
}

bool Sensors::bmeInit(uint8_t i) {
    State &s = st_[i];
    uint8_t id = 0;
    if (!i2cReadReg(s.addr, 0xD0, &id, 1) || (id != 0x60 && id != 0x58 && id != 0x56 && id != 0x57)) {
        // Thử địa chỉ còn lại (0x76 <-> 0x77)
        if (cfg_.s[i].addr) return false;
        s.addr = s.addr == 0x76 ? 0x77 : 0x76;
        if (!i2cReadReg(s.addr, 0xD0, &id, 1) || (id != 0x60 && id != 0x58 && id != 0x56 && id != 0x57)) return false;
    }
    s.bme = id == 0x60;
    uint8_t c[26];
    if (!i2cReadReg(s.addr, 0x88, c, 26)) return false;
    auto u16 = [&](int k) { return (uint16_t)(c[k] | (c[k + 1] << 8)); };
    s.cal[0] = u16(0);                         // T1
    s.calS[0] = (int16_t)u16(2);               // T2
    s.calS[1] = (int16_t)u16(4);               // T3
    s.cal[1] = u16(6);                         // P1
    for (int k = 0; k < 8; k++) s.calS[2 + k] = (int16_t)u16(8 + k * 2);  // P2..P9
    s.cal[2] = c[25];                          // H1
    if (s.bme) {
        uint8_t h[7];
        if (!i2cReadReg(s.addr, 0xE1, h, 7)) return false;
        s.calS[10] = (int16_t)(h[0] | (h[1] << 8));            // H2
        s.cal[3] = h[2];                                       // H3
        s.calS[11] = (int16_t)((h[3] << 4) | (h[4] & 0x0F));   // H4
        s.cal[4] = (uint16_t)(int16_t)((h[5] << 4) | (h[4] >> 4));  // H5
        s.cal[5] = (uint16_t)(int16_t)(int8_t)h[6];            // H6
        uint8_t hum[] = {0xF2, 0x01};
        i2cWrite(s.addr, hum, 2);
    }
    uint8_t meas[] = {0xF4, 0x27}, conf[] = {0xF5, 0xA0};  // x1, chế độ đo liên tục, nghỉ 1 giây
    return i2cWrite(s.addr, conf, 2) && i2cWrite(s.addr, meas, 2);
}

bool Sensors::bmeRead(uint8_t i, float out[3]) {
    State &s = st_[i];
    uint8_t d[8];
    if (!i2cReadReg(s.addr, 0xF7, d, 8)) return false;
    int32_t adcP = ((int32_t)d[0] << 12) | ((int32_t)d[1] << 4) | (d[2] >> 4);
    int32_t adcT = ((int32_t)d[3] << 12) | ((int32_t)d[4] << 4) | (d[5] >> 4);
    int32_t adcH = ((int32_t)d[6] << 8) | d[7];
    int32_t T1 = s.cal[0], T2 = s.calS[0], T3 = s.calS[1];
    int32_t v1 = ((((adcT >> 3) - (T1 << 1))) * T2) >> 11;
    int32_t v2 = (((((adcT >> 4) - T1) * ((adcT >> 4) - T1)) >> 12) * T3) >> 14;
    int32_t tFine = v1 + v2;
    out[0] = ((tFine * 5 + 128) >> 8) / 100.0f;

    int64_t P1 = s.cal[1], P2 = s.calS[2], P3 = s.calS[3], P4 = s.calS[4], P5 = s.calS[5], P6 = s.calS[6], P7 = s.calS[7], P8 = s.calS[8], P9 = s.calS[9];
    int64_t a = (int64_t)tFine - 128000;
    int64_t b = a * a * P6;
    b += (a * P5) << 17;
    b += P4 << 35;
    a = ((a * a * P3) >> 8) + ((a * P2) << 12);
    a = ((((int64_t)1) << 47) + a) * P1 >> 33;
    if (a == 0) {
        out[2] = NAN;
    } else {
        int64_t p = 1048576 - adcP;
        p = (((p << 31) - b) * 3125) / a;
        a = (P9 * (p >> 13) * (p >> 13)) >> 25;
        b = (P8 * p) >> 19;
        p = ((p + a + b) >> 8) + (P7 << 4);
        out[2] = (p / 256.0f) / 100.0f;  // hPa
    }

    if (s.bme && adcH != 0x8000) {
        int32_t H1 = s.cal[2], H2 = s.calS[10], H3 = s.cal[3], H4 = s.calS[11], H5 = (int16_t)s.cal[4], H6 = (int16_t)s.cal[5];
        int32_t x = tFine - 76800;
        x = (((((adcH << 14) - (H4 << 20) - (H5 * x)) + 16384) >> 15) *
             (((((((x * H6) >> 10) * (((x * H3) >> 11) + 32768)) >> 10) + 2097152) * H2 + 8192) >> 14));
        x = x - (((((x >> 15) * (x >> 15)) >> 7) * H1) >> 4);
        x = x < 0 ? 0 : x > 419430400 ? 419430400 : x;
        out[1] = (x >> 12) / 1024.0f;
    } else {
        out[1] = NAN;  // BMP280 không đo độ ẩm
    }
    return out[0] > -40 && out[0] < 85;
}

}  // namespace hg
