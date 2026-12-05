#include "rules.h"

#include <ArduinoJson.h>
#include <math.h>
#include <time.h>

static uint8_t parseOp(const char *s) {
    if (!strcmp(s, "<")) return 1;
    if (!strcmp(s, ">=")) return 2;
    if (!strcmp(s, "<=")) return 3;
    if (!strcmp(s, "==") || !strcmp(s, "=")) return 4;
    if (!strcmp(s, "!=")) return 5;
    return 0;  // ">"
}

static SchedTime parseTime(JsonVariantConst v) {
    SchedTime t;
    const char *kind = v["kind"] | "time";
    t.kind = !strcmp(kind, "sunset") ? 1 : !strcmp(kind, "sunrise") ? 2 : 0;
    int h = 0, m = 0;
    sscanf(v["time"] | "00:00", "%d:%d", &h, &m);
    t.minutes = constrain(h, 0, 23) * 60 + constrain(m, 0, 59);
    t.offset = v["offset"] | 0;
    return t;
}

static uint32_t secs(JsonVariantConst v, uint32_t maxS = 7 * 86400) {
    long s = v | 0L;
    return (uint32_t)constrain(s, 0L, (long)maxS) * 1000UL;
}

bool Rules::load(const char *json, size_t len) {
    if (!json || !len) {
        rules_.clear();
        autoOff_.clear();
        return true;
    }
    JsonDocument doc;
    if (deserializeJson(doc, json, len)) return false;
    JsonArrayConst arr = doc["list"];
    if (arr.isNull()) return false;

    std::vector<Rule> next;
    for (JsonObjectConst o : arr) {
        Rule r;
        r.id = (const char *)(o["id"] | "");
        r.name = (const char *)(o["n"] | "");
        r.enabled = (o["en"] | 1) != 0;
        r.days = (uint8_t)(o["days"] | 0x7F);
        r.restart = (o["re"] | 1) != 0;
        r.coolMs = secs(o["cool"]);
        for (JsonObjectConst t : o["tr"].as<JsonArrayConst>()) {
            Trigger x;
            const char *k = t["t"] | "s";
            x.key = (const char *)(t["k"] | "");
            if (!strcmp(k, "e")) { x.kind = TR_EVENT; x.ev = t["ev"] | 0; }
            else if (!strcmp(k, "d")) { x.kind = TR_DEVICE; x.on = t["on"].isNull() ? -1 : (int8_t)(t["on"].as<int>() ? 1 : 0); }
            else if (!strcmp(k, "t")) { x.kind = TR_TIME; x.at = parseTime(t); }
            else {
                x.kind = TR_SENSOR;
                x.idx = t["i"] | 0;
                x.op = parseOp(t["op"] | ">");
                x.val = t["v"] | 0.0f;
                x.hys = fabsf(t["h"] | 0.0f);
                x.forMs = secs(t["for"]);
            }
            if (x.kind == TR_TIME || x.key.length()) r.tr.push_back(x);
        }
        for (JsonObjectConst c : o["cd"].as<JsonArrayConst>()) {
            Cond x;
            const char *k = c["t"] | "s";
            x.key = (const char *)(c["k"] | "");
            if (!strcmp(k, "d")) { x.kind = 1; x.on = (c["on"] | 1) ? 1 : 0; }
            else if (!strcmp(k, "w")) { x.kind = 2; x.a = parseTime(c["a"]); x.b = parseTime(c["b"]); }
            else { x.kind = 0; x.idx = c["i"] | 0; x.op = parseOp(c["op"] | ">"); x.val = c["v"] | 0.0f; }
            r.cd.push_back(x);
        }
        for (JsonObjectConst a : o["do"].as<JsonArrayConst>()) {
            Action x;
            const char *k = a["t"] | "d";
            if (!strcmp(k, "w")) { x.kind = 1; x.ms = max<uint32_t>(secs(a["s"]), 100); }
            else if (!strcmp(k, "n")) {
                x.kind = 2;
                x.level = (const char *)(a["l"] | "info");
                x.title = (const char *)(a["ti"] | "");
                x.text = (const char *)(a["x"] | "");
            } else {
                x.kind = 0;
                x.key = (const char *)(a["k"] | "");
                x.on = (int8_t)constrain((int)(a["on"] | 1), 0, 2);
                x.ms = secs(a["max"]);
                if (!x.key.length()) continue;
            }
            r.act.push_back(x);
        }
        if (r.id.length() && !r.tr.empty() && !r.act.empty()) next.push_back(r);
    }
    rules_ = next;
    autoOff_.clear();  // luật đổi: hẹn tắt cũ bỏ (thiết bị vẫn giữ trạng thái hiện tại)
    return true;
}

// =============================================================
bool Rules::compare(uint8_t op, float v, float t) {
    switch (op) {
        case OP_LT: return v < t;
        case OP_GE: return v >= t;
        case OP_LE: return v <= t;
        case OP_EQ: return fabsf(v - t) < 0.001f;
        case OP_NE: return fabsf(v - t) >= 0.001f;
        default: return v > t;
    }
}

/** Có độ trễ: đã đúng thì phải lùi quá ngưỡng 1 đoạn "hys" mới coi là sai (chống bật tắt liên tục). */
bool Rules::truthWithHys(const Trigger &t, float v) const {
    if (!t.truth || t.hys <= 0) return compare(t.op, v, t.val);
    switch (t.op) {
        case OP_GT: case OP_GE: return v > t.val - t.hys;
        case OP_LT: case OP_LE: return v < t.val + t.hys;
        default: return compare(t.op, v, t.val);
    }
}

void Rules::localTime(uint32_t epoch, int &minute, int &wday, int &yday) const {
    int tz = clock_ ? clock_->tzMin() : 420;
    time_t local = (time_t)epoch + tz * 60;
    struct tm t;
    gmtime_r(&local, &t);
    minute = t.tm_hour * 60 + t.tm_min;
    wday = t.tm_wday;
    yday = t.tm_yday + 1;
}

bool Rules::conditionsOk(const Rule &r, uint32_t epoch) const {
    int minute = 0, wday = 0, yday = 1;
    bool hasTime = epoch && clock_;
    if (hasTime) localTime(epoch, minute, wday, yday);
    if (r.days != 0x7F) {
        if (!hasTime || !(r.days & (1 << wday))) return false;
    }
    for (const Cond &c : r.cd) {
        if (c.kind == 0) {
            float v;
            if (!env_.sensor || !env_.sensor(c.key, c.idx, v) || isnan(v) || !compare(c.op, v, c.val)) return false;
        } else if (c.kind == 1) {
            int s = env_.state ? env_.state(c.key) : -1;
            if (s < 0 || s != c.on) return false;
        } else {
            if (!hasTime) return false;   // chưa có giờ: không đoán
            int a = clock_->minutesOf(c.a, yday), b = clock_->minutesOf(c.b, yday);
            bool in = a <= b ? (minute >= a && minute < b) : (minute >= a || minute < b);  // qua nửa đêm
            if (!in) return false;
        }
    }
    return true;
}

void Rules::fire(Rule &r, uint32_t now) {
    if (!r.enabled) return;
    if (r.everRun && now - r.lastRun < 250) return;                 // chặn luật tự gọi nhau liên tục
    if (r.everRun && r.coolMs && now - r.lastRun < r.coolMs) return;
    if (r.running && !r.restart) return;
    if (!conditionsOk(r, epoch_)) return;
    r.running = true;
    r.step = 0;
    r.waitUntil = 0;
    r.lastRun = now;
    r.everRun = true;
    Serial.printf("[rule] %s\n", r.name.length() ? r.name.c_str() : r.id.c_str());
    runSteps(r, now);
}

void Rules::runSteps(Rule &r, uint32_t now) {
    while (r.running && r.step < r.act.size()) {
        const Action &a = r.act[r.step];
        if (a.kind == 1) {
            if (!r.waitUntil) { r.waitUntil = now + a.ms; if (!r.waitUntil) r.waitUntil = 1; return; }
            if ((int32_t)(now - r.waitUntil) < 0) return;
            r.waitUntil = 0;
        } else if (a.kind == 0) {
            bool on = a.on == 2 ? !(env_.state && env_.state(a.key) == 1) : a.on == 1;
            autoOff_.erase(std::remove_if(autoOff_.begin(), autoOff_.end(), [&](const AutoOff &x) { return x.key == a.key; }), autoOff_.end());
            if (on && a.ms) autoOff_.push_back({a.key, now + a.ms});
            if (env_.cmd) env_.cmd(a.key, on);
        } else if (env_.notify) {
            env_.notify(a.level, a.title.length() ? a.title : r.name, a.text, r.id);
        }
        r.step++;
    }
    r.running = false;
}

// =============================================================
void Rules::onSensor(const String &key, uint8_t count, const float v[3]) {
    uint32_t now = millis();
    for (Rule &r : rules_) {
        for (Trigger &t : r.tr) {
            if (t.kind != TR_SENSOR || t.key != key || t.idx >= count || isnan(v[t.idx])) continue;
            bool truth = truthWithHys(t, v[t.idx]);
            if (!t.known) {
                // Giá trị đầu tiên sau khi khởi động: điều kiện tức thì không chạy (tránh bật bừa),
                // điều kiện "giữ đủ N giây" thì bắt đầu đếm luôn.
                t.known = true;
                t.truth = truth;
                t.since = now;
                t.fired = truth && !t.forMs;
                continue;
            }
            if (truth && !t.truth) { t.since = now; t.fired = false; }
            t.truth = truth;
            if (!truth) t.fired = false;
            if (t.truth && !t.fired && now - t.since >= t.forMs) {
                t.fired = true;
                fire(r, now);
            }
        }
    }
}

void Rules::onEvent(const String &key, uint8_t ev) {
    uint32_t now = millis();
    for (Rule &r : rules_)
        for (const Trigger &t : r.tr)
            if (t.kind == TR_EVENT && t.key == key && (!t.ev || t.ev == ev)) { fire(r, now); break; }
}

void Rules::onDevice(const String &key, bool on) {
    uint32_t now = millis();
    if (!on) autoOff_.erase(std::remove_if(autoOff_.begin(), autoOff_.end(), [&](const AutoOff &x) { return x.key == key; }), autoOff_.end());
    for (Rule &r : rules_)
        for (const Trigger &t : r.tr)
            if (t.kind == TR_DEVICE && t.key == key && (t.on < 0 || t.on == (on ? 1 : 0))) { fire(r, now); break; }
}

void Rules::loop(uint32_t epoch) {
    epoch_ = epoch;
    uint32_t now = millis();
    for (Rule &r : rules_) {
        // "Giữ đủ N giây": cảm biến không báo lại (vẫn y nguyên) nên phải tự đếm giờ
        for (Trigger &t : r.tr) {
            if (t.kind == TR_SENSOR && t.known && t.truth && !t.fired && now - t.since >= t.forMs) {
                t.fired = true;
                fire(r, now);
            }
        }
        if (r.running) runSteps(r, now);
    }
    for (auto it = autoOff_.begin(); it != autoOff_.end();) {
        if ((int32_t)(now - it->at) >= 0) {
            String key = it->key;
            it = autoOff_.erase(it);
            Serial.printf("[rule] tự tắt %s (hết thời gian an toàn)\n", key.c_str());
            if (env_.cmd) env_.cmd(key, false);
        } else ++it;
    }
    // Hẹn giờ: kiểm tra mỗi 5 giây, mỗi ngày chạy 1 lần (trễ tối đa 2 phút nếu vừa khởi động lại)
    if (!epoch || !clock_ || now - tickAt_ < 5000) return;
    tickAt_ = now;
    int minute, wday, yday;
    localTime(epoch, minute, wday, yday);
    uint32_t day = (uint32_t)((epoch + (clock_->tzMin() * 60)) / 86400);
    for (Rule &r : rules_) {
        for (Trigger &t : r.tr) {
            if (t.kind != TR_TIME) continue;
            int at = clock_->minutesOf(t.at, yday);
            uint32_t mark = day * 1440 + at + 1;
            if (minute >= at && minute - at <= 2 && t.mark != mark) {
                t.mark = mark;
                fire(r, now);
            }
        }
    }
}

String Rules::status() const {
    String s = String(rules_.size()) + " luật";
    for (const Rule &r : rules_) {
        s += "\n   - " + (r.name.length() ? r.name : r.id) + (r.enabled ? "" : " (đang tắt)") + (r.running ? " [đang chạy]" : "");
    }
    if (!autoOff_.empty()) s += "\n   hẹn tự tắt: " + String(autoOff_.size());
    return s;
}
