// =============================================================
// ESP TRUNG TÂM (ESP32-S3) - cầu nối App <-> HiveMQ <-> các ESP phòng
// -------------------------------------------------------------
// Việc của ESP trung tâm:
//   1. Nối WiFi (có WiFi dự phòng) + HiveMQ qua TLS (kiểm tra chứng chỉ máy chủ).
//   2. Nhận bảng kênh từ app (hg/node/<số>/config), lưu flash, gửi xuống ESP phòng.
//   3. Nhận lệnh bật/tắt (hg/dev/<key>/set) -> gửi ESP phòng qua ESP-NOW,
//      tự GỬI LẠI nếu rớt gói, ESP phòng báo xong mới báo app (đúng sự thật).
//   4. Theo dõi sức khỏe từng ESP: online/offline, nhiệt độ, lý do khởi động lại.
//   5. Tự chạy lịch hẹn giờ (kể cả khi tắt app).
//   6. Cập nhật firmware qua mạng cho chính nó và cho các ESP phòng (app bấm "Cập nhật").
// Không bao giờ dùng delay() dài: mất mạng vẫn chạy lịch, vẫn điều khiển ESP phòng.
// Giao thức MQTT: docs/giao-thuc.md. Gói ESP-NOW: lib/hgcore/hg_msgs.h
// =============================================================
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_arduino_version.h>
#include <esp_task_wdt.h>
#include <mbedtls/md.h>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <vector>

#include "ca_cert.h"
#include "hg_config.h"
#include "hg_link.h"
#include "hg_outputs.h"
#include "hg_secrets.h"
#include "hg_sensors.h"
#include "hg_sys.h"
#include "rules.h"
#include "schedules.h"
#include "telegram.h"

using namespace hg;

// WiFi, MQTT, khóa mạng: đọc từ flash (xem hg_secrets.h). KHÔNG nằm trong file cập nhật công khai.
static Secrets sec;

static const uint32_t WDT_TIMEOUT_S = 30;
static const uint32_t CMD_RETRY_MS = 150;     // gửi lại lệnh nếu chưa có ACK: 150, 300, 450... ms
static const uint8_t CMD_MAX_TRIES = 5;
static const uint32_t STATE_WAIT_MS = 8000;   // đã nhận lệnh, chờ servo gạt xong (có thể đang xếp hàng)
static const uint32_t CONFIG_RETRY_MS = 3000;
static const uint32_t TEMP_EVERY_MS = 10000;

static WiFiClientSecure tls;
static PubSubClient mqtt(tls);
static Preferences prefs;
static Outputs outputs;   // thiết bị cắm thẳng vào ESP trung tâm (nếu có)
static Led led;
static Button button;
static Schedules schedules;
static Rules rules;          // luật tự động (rules.h)
static Sensors localSensors; // cảm biến cắm thẳng vào ESP trung tâm (nếu có)

// ---------- Giá trị cảm biến mới nhất (key cảm biến -> giá trị) ----------
struct SenVal {
    float v[3] = {0, 0, 0};
    uint8_t n = 0;
    uint32_t at = 0;       // lúc nhận (millis)
    uint32_t pubAt = 0;    // lúc gửi lên máy chủ
    bool dirty = false;    // có giá trị mới chưa gửi (đang giãn nhịp gửi)
};
static std::map<String, SenVal> senVals;

// ---------- Thông tin từng ESP ----------
struct NodeInfo {
    bool hasMac = false;
    uint8_t mac[6] = {0};
    uint32_t lastSeen = 0;
    bool online = false;
    bool hasTable = false;
    Table table = {};
    std::vector<String> keys;   // keys[i] = key của thiết bị thứ i trong bảng
    std::vector<String> names;  // tên hiển thị (vd "Đèn ngủ · Phòng ngủ 1"), cho bot Telegram
    uint32_t cfgSentAt = 0;
    bool hasHb = false;
    MsgHeartbeat hb = {};
    uint32_t healthAt = 0;
    uint32_t hotWarnAt = 0;
    bool bootReported = true;
    bool tgOffAlerted = false;  // đã báo Telegram "mất kết nối" (để báo lại khi có lại)
    uint8_t stairsHw = 0xFF;    // cầu thang: mạch / cảm biến nào đang chạy (SI_*), 0xFF = chưa biết
    uint32_t stairsSentAt = 0;  // lần cuối gửi cài đặt cầu thang
    // Cảm biến (app khai báo, gửi kèm bảng kênh)
    MsgSensorsCfg sens = {};
    std::vector<String> skeys;  // skeys[i] = key cảm biến thứ i
    uint32_t sensCrc = 0;       // ESP báo đang giữ danh sách nào
    bool sensKnown = false;     // ESP đã báo (bản firmware có cảm biến)
    uint8_t sensOk = 0;
    uint32_t sensSentAt = 0;
};
static std::map<uint8_t, NodeInfo> nodes;

struct Route { uint8_t node; uint8_t idx; };
static std::map<String, Route> routes;       // key thiết bị -> ESP nào, dòng nào
static std::map<String, bool> published;     // trạng thái đã báo app (tránh gửi lặp)
static std::map<String, String> attrs;       // cài đặt thiết bị (cầu thang) đang có trên máy chủ
static std::map<String, String> devName;     // key -> tên hiển thị (cho bot Telegram)
static std::map<String, uint32_t> onSince;   // key -> lúc bắt đầu bật (nhắc "đèn bật quá lâu")
static std::set<String> lightsKeep;          // đèn người dùng bấm "Để nguyên": thôi nhắc tới khi tắt

// Lệnh bật/tắt gửi từ Telegram: chờ ESP báo XONG thật mới trả lời "đã bật"
struct TgWait { int64_t chat; bool want; uint32_t at; };
static std::map<String, TgWait> tgWait;

// Gộp tin "mất kết nối" / "có lại" của nhiều ESP xảy ra gần nhau thành 1 tin
// (vd mất điện cả nhà: 1 tin "3 ESP mất kết nối" thay vì 3 tin). Gửi sau 20 giây kể từ tin đầu.
struct LinkBatch { std::vector<uint8_t> ids; uint32_t at = 0; };
static LinkBatch offBatch, onBatch;

static void batchAdd(LinkBatch &b, uint8_t id) {
    if (b.ids.empty()) b.at = millis();
    if (std::find(b.ids.begin(), b.ids.end(), id) == b.ids.end()) b.ids.push_back(id);
}

/** Bỏ id khỏi đợt đang chờ gửi. true = có trong đó (tin chưa kịp gửi). */
static bool batchRemove(LinkBatch &b, uint8_t id) {
    auto it = std::find(b.ids.begin(), b.ids.end(), id);
    if (it == b.ids.end()) return false;
    b.ids.erase(it);
    return true;
}

struct Pending {
    uint32_t id;
    String key;
    uint8_t node, idx;
    bool on;
    uint8_t tries;
    uint32_t nextAt;
    bool acked;
    uint32_t ackAt;
};
static std::vector<Pending> pending;
static uint32_t nextCmdId = 1;

// ---------- Trạng thái kết nối ----------
static uint32_t wifiLastOk = 0, wifiConnectedAt = 0;
static bool wifiWasConnected = false, usingBackup = false;
static uint32_t mqttRetryAt = 0, mqttBackoff = 1000;
static bool mqttAuthFail = false, linkOk = false, bootLogPending = true;
static uint32_t beaconAt = 0, tempAt = 0, healthAt = 0, schedAt = 0, nodesAt = 0, statesSaveAt = 0, rulesAt = 0;
static uint16_t savedLocalStates = 0;

static const char *const DEV = "hg/dev/";

// =============================================================
// Tiện ích
// =============================================================
static String toStr(const uint8_t *p, unsigned int len) {
    String s;
    s.reserve(len + 1);
    for (unsigned int i = 0; i < len; i++) s += (char)p[i];
    return s;
}

static String nodeTopic(uint8_t id, const char *what) { return "hg/node/" + String(id) + "/" + what; }

static bool publishRaw(const String &topic, const String &payload, bool retained) {
    if (!mqtt.connected()) return false;
    // Máy chủ EMQX miễn phí cho gửi tối đa 10 tin / giây: giữ ở 8 tin / giây cho chắc.
    // Bình thường không bao giờ chạm tới; chỉ lúc vừa kết nối (gửi dồn tình trạng các ESP) mới phải chờ chút.
    static uint32_t sentAt[8] = {0};
    static uint8_t slot = 0;
    int32_t wait = 1000 - (int32_t)(millis() - sentAt[slot]);
    if (sentAt[slot] && wait > 0) delay(wait);
    sentAt[slot] = millis();
    slot = (slot + 1) % 8;
    return mqtt.publish(topic.c_str(), (const uint8_t *)payload.c_str(), payload.length(), retained);
}

static void publishJson(const String &topic, JsonDocument &doc, bool retained) {
    doc["v"] = 1;
    String s;
    serializeJson(doc, s);
    publishRaw(topic, s, retained);
}

static String nodeLabel(uint8_t id) { return id == HG_MASTER_ID ? String("ESP trung tâm") : "ESP " + String(id); }

// ----- Trình bày tin Telegram (parse_mode HTML: <b>đậm</b>, <i>nghiêng</i>) -----
/** Chữ do người dùng đặt (tên đèn, phòng...) phải "thoát" &, <, > trước khi chèn vào tin HTML. */
static String esc(const String &s) {
    String o;
    o.reserve(s.length() + 8);
    for (unsigned int i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else o += c;
    }
    return o;
}

/** "22:41" theo giờ nhà (múi giờ app gửi kèm lịch hẹn, mặc định GMT+7). "" khi chưa có giờ. */
static String clockText() {
    uint32_t t = net.now();
    if (!t) return "";
    t += schedules.tzMin() * 60;
    char b[8];
    snprintf(b, sizeof(b), "%02u:%02u", (unsigned)((t / 3600) % 24), (unsigned)((t / 60) % 60));
    return b;
}

/** Dòng giờ cuối tin: "\n<i>22:41</i>". */
static String whenLine() {
    String c = clockText();
    return c.length() ? "\n<i>" + c + "</i>" : "";
}

/** Các phòng của 1 ESP, lấy từ tên thiết bị app gửi ("Đèn ngủ · Phòng ngủ 1" -> "Phòng ngủ 1"). */
static String roomsOf(uint8_t id) {
    auto it = nodes.find(id);
    if (it == nodes.end()) return "";
    String out;
    for (const String &n : it->second.names) {
        int p = n.indexOf(" · ");
        if (p < 0) continue;
        String room = n.substring(p + strlen(" · "));
        if (room.length() && out.indexOf(room) < 0) out += (out.length() ? ", " : "") + room;
    }
    return out;
}

/** "ESP 2 (Phòng ngủ 2)" - để biết ngay ESP nào ở đâu. */
static String nodeWhere(uint8_t id) {
    String r = roomsOf(id);
    return nodeLabel(id) + (r.length() ? " (" + r + ")" : "");
}

// ----- Thông báo cho "đảo" (IslandDrop trên Android, Atoll trên Windows) -----
// Kênh hg/notify, KHÔNG giữ lại: máy nào đang nghe thì hiện ngay (xem docs/thong-bao-dao.md).
// level: "info" (hiện nhỏ) | "warn" (hiện lâu hơn) | "alarm" (đè lên nhạc / hẹn giờ + rung).
// cat: loại để đảo chọn biểu tượng: offline, online, hot, error, ota, light, motion, door...
// Cùng key không lặp lại trong 10 phút (giống Telegram), để đảo không bị dội tin.
static std::map<String, uint32_t> notifyAt;

static void notify(const char *level, const char *cat, const String &key, const String &title, const String &text) {
    uint32_t now = millis();
    auto it = notifyAt.find(key);
    if (it != notifyAt.end() && now - it->second < 600000) return;
    notifyAt[key] = now;
    if (notifyAt.size() > 64) notifyAt.clear();  // giới hạn bộ nhớ
    JsonDocument d;
    d["id"] = String(esp_random(), HEX);  // để đảo bỏ tin trùng (gửi lại do mạng)
    d["level"] = level;
    d["cat"] = cat;
    d["title"] = title;
    d["text"] = text;
    if (net.now()) d["ts"] = net.now();
    publishJson("hg/notify", d, false);
}

static void publishLog(uint8_t node, const String &msg, tg::Alert kind = tg::AL_ERROR) {
    Serial.printf("[log] ESP %u: %s\n", node, msg.c_str());
    JsonDocument d;
    d["msg"] = msg;
    publishJson(nodeTopic(node, "log"), d, false);
    const char *icon = kind == tg::AL_HOT ? "🌡️ " : kind == tg::AL_OTA ? "🆙 " : "⚠️ ";
    const char *head = kind == tg::AL_ERROR ? "Lỗi · " : "";
    tg::alert(kind, msg.substring(0, 60), String(icon) + "<b>" + head + esc(nodeWhere(node)) + "</b>\n" + esc(msg) + whenLine());
    notify(kind == tg::AL_OTA ? "info" : "warn", kind == tg::AL_HOT ? "hot" : kind == tg::AL_OTA ? "ota" : "error",
           msg.substring(0, 60), nodeLabel(node), msg);
}

static String nameOf(const String &key) {
    auto it = devName.find(key);
    return it != devName.end() && it->second.length() ? it->second : key;
}

static void publishState(const String &key, bool on) {
    auto prev = published.find(key);
    bool changed = prev != published.end() && prev->second != on;  // lần đầu biết trạng thái: không tính là "vừa bật"
    published[key] = on;
    if (changed) rules.onDevice(key, on);
    if (on) { if (!onSince.count(key)) onSince[key] = millis(); }
    else {
        onSince.erase(key);
        lightsKeep.erase(key);
    }
    auto w = tgWait.find(key);
    if (w != tgWait.end() && w->second.want == on) {
        tg::send(w->second.chat, String(on ? "💡 Đã bật <b>" : "⚫ Đã tắt <b>") + esc(nameOf(key)) + "</b>");
        tgWait.erase(w);
    }
    JsonDocument d;
    d["on"] = on;
    publishJson(String(DEV) + key + "/state", d, true);
}

static void publishStatus(uint8_t node, bool online) {
    JsonDocument d;
    d["online"] = online;
    publishJson(nodeTopic(node, "status"), d, true);
}

static void publishTemp(uint8_t node, float t) {
    JsonDocument d;
    d["t"] = roundf(t * 10) / 10;
    if (net.now()) d["ts"] = net.now();
    publishJson(nodeTopic(node, "temp"), d, false);
}

static bool isBadReset(uint8_t code) {
    String r = resetText(code);
    return r == "PANIC" || r == "WATCHDOG" || r == "BROWNOUT";
}

static String resetAdvice(uint8_t code) {
    String r = resetText(code);
    if (r == "BROWNOUT") return " (SỤT ÁP: kiểm tra nguồn, servo có dùng nguồn 5V riêng không?)";
    if (r == "WATCHDOG") return " (bị treo, chó canh đã tự khởi động lại)";
    if (r == "PANIC") return " (lỗi phần mềm, đã tự khởi động lại)";
    return "";
}

// =============================================================
// Lưu / đọc flash
// =============================================================
static void saveIds() {
    std::vector<uint8_t> ids;
    for (auto &kv : nodes) if (kv.second.hasTable) ids.push_back(kv.first);
    prefs.putBytes("ids", ids.data(), ids.size());
}

static void saveConfigJson(uint8_t id, const String &json) {
    String k = "c" + String(id);
    size_t len = prefs.getBytesLength(k.c_str());
    if (len == json.length()) {
        std::vector<uint8_t> old(len);
        prefs.getBytes(k.c_str(), old.data(), len);
        if (!memcmp(old.data(), json.c_str(), len)) return;  // không đổi: khỏi ghi (đỡ mòn flash)
    }
    prefs.putBytes(k.c_str(), json.c_str(), json.length());
}

static String loadBlob(const char *key) {
    size_t len = prefs.getBytesLength(key);
    if (!len) return "";
    std::vector<uint8_t> buf(len);
    prefs.getBytes(key, buf.data(), len);
    return toStr(buf.data(), len);
}

// =============================================================
// Bảng kênh
// =============================================================
/** Danh sách cảm biến của 1 ESP (app gửi kèm bảng kênh: "sensors": [{k, t, p, p2, f, ad, m, a, b, pe}]). */
static void parseSensors(JsonArrayConst list, MsgSensorsCfg &c, std::vector<String> &keys) {
    c = {};
    keys.clear();
    static const char *const TYPES[] = {"", "digital", "analog", "vl53l0x", "ultrasonic", "dht", "bh1750", "sht3x", "aht", "bme280", "ds18b20"};
    for (JsonObjectConst s : list) {
        if (c.n >= HG_MAX_SENSORS) break;
        const char *k = s["k"] | "";
        const char *t = s["t"] | "";
        uint8_t type = 0;
        for (uint8_t i = 1; i < sizeof(TYPES) / sizeof(TYPES[0]); i++) if (!strcmp(t, TYPES[i])) type = i;
        if (!*k || !type) continue;
        SensorDef &d = c.s[c.n++];
        d.type = type;
        d.pin = (int8_t)(s["p"] | -1);
        d.pin2 = (int8_t)(s["p2"] | -1);
        d.flags = (uint8_t)(s["f"] | 0);
        d.addr = (uint8_t)(s["ad"] | 0);
        d.mode = (uint8_t)(s["m"] | 0);
        d.a = (uint16_t)(s["a"] | 0);
        d.b = (uint16_t)(s["b"] | 0);
        d.period = (uint16_t)(s["pe"] | 0);
        keys.push_back(String(k));
    }
    c.crc = sensorsCrc(c);
}

static bool parseNodeConfig(const String &json, Table &t, std::vector<String> &keys, std::vector<String> &names,
                            MsgSensorsCfg &sens, std::vector<String> &skeys) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return false;
    JsonArrayConst list = doc["devices"];
    if (list.isNull()) return false;
    parseSensors(doc["sensors"], sens, skeys);
    t = {};
    keys.clear();
    names.clear();
    for (JsonObjectConst d : list) {
        if (t.n >= HG_MAX_DEVICES) break;
        const char *a = d["a"] | "";
        Entry e = {};
        if (!strcmp(a, "servo")) e.act = ACT_SERVO;
        else if (!strcmp(a, "relay")) e.act = ACT_RELAY;
        else if (!strcmp(a, "stairs")) e.act = ACT_STAIRS;
        else continue;
        e.ch = d["ch"] | 0;
        if (e.act != ACT_STAIRS && (e.ch < 1 || e.ch > 16)) continue;
        if (e.act == ACT_STAIRS) {
            // Cầu thang: on = số bậc, cờ = loại mạch (app gửi {steps, drv})
            e.ch = 0;
            e.on = (uint8_t)constrain((int)(d["steps"] | 13), 1, 32);
            if (!strcmp(d["drv"] | "", "pca9685")) e.flags |= FLAG_STAIRS_PCA;
        } else {
            e.on = d["on"] | 0;      // mặc định giống app: BẬT 0°, TẮT 180°, nghỉ 90°
            e.off = d["off"] | 180;
            e.rest = d["rest"] | 90;
            if ((d["lo"] | 0) != 0) e.flags |= FLAG_RELAY_LOW;
        }
        const char *k = d["k"] | "";
        if (!*k) continue;
        t.e[t.n++] = e;
        keys.push_back(String(k));
        names.push_back(String(d["n"] | ""));
    }
    t.rev = tableCrc(t);
    return true;
}

static void rebuildRoutes() {
    routes.clear();
    devName.clear();
    for (auto &kv : nodes) {
        if (!kv.second.hasTable) continue;
        for (size_t i = 0; i < kv.second.keys.size(); i++) {
            routes[kv.second.keys[i]] = {kv.first, (uint8_t)i};
            if (i < kv.second.names.size()) devName[kv.second.keys[i]] = kv.second.names[i];
        }
    }
}

static void sendConfig(uint8_t id) {
    NodeInfo &n = nodes[id];
    if (!n.hasMac || !n.hasTable || !linkOk) return;
    size_t len = offsetof(Table, e) + n.table.n * sizeof(Entry);
    net.send(n.mac, MSG_CONFIG, id, &n.table, len);
    n.cfgSentAt = millis();
}

/** Gửi danh sách cảm biến cho ESP phòng (ESP bản cũ không biết loại gói này -> tự bỏ qua). */
static void sendSensors(uint8_t id) {
    NodeInfo &n = nodes[id];
    if (!n.hasMac || !n.hasTable || !linkOk || id == HG_MASTER_ID) return;
    if (!n.sens.n && !n.sensKnown) return;  // không có cảm biến, ESP cũng chưa từng báo: khỏi gửi
    size_t len = offsetof(MsgSensorsCfg, s) + n.sens.n * sizeof(SensorDef);
    net.send(n.mac, MSG_SENSORS_CFG, id, &n.sens, len);
    n.sensSentAt = millis();
}

/** Chân GPIO đang dùng cho thiết bị (bit g = GPIO g) -> cảm biến không được dùng trùng. */
static uint64_t busyPinsOf(const Table &t) {
    uint64_t m = 0;
    for (uint8_t i = 0; i < t.n; i++) {
        uint8_t ch = t.e[i].ch;
        if (ch >= 1 && ch <= 8 && HG_CH_PINS[ch - 1] >= 0) m |= 1ULL << HG_CH_PINS[ch - 1];
    }
    return m;
}

/** Trạng thái đã biết (theo key) -> dạng bit cho bảng mới. */
static uint16_t statesFromPublished(const NodeInfo &n) {
    uint16_t s = 0;
    for (size_t i = 0; i < n.keys.size(); i++) {
        auto it = published.find(n.keys[i]);
        if (it != published.end() && it->second) s |= (1u << i);
    }
    return s;
}

static void applyLocalTable() {
    NodeInfo &n = nodes[HG_MASTER_ID];
    if (!n.hasTable) return;
    uint16_t s = savedLocalStates ? savedLocalStates : statesFromPublished(n);
    outputs.apply(n.table, s);
    localSensors.configure(n.sens, busyPinsOf(n.table));
}

static void handleNodeConfig(uint8_t id, const uint8_t *payload, unsigned int len) {
    NodeInfo &n = nodes[id];
    if (len == 0) {
        // ESP đã bị xóa khỏi nhà
        n.hasTable = false;
        n.keys.clear();
        n.names.clear();
        n.table = {};
        prefs.remove(("c" + String(id)).c_str());
        saveIds();
        rebuildRoutes();
        return;
    }
    String json = toStr(payload, len);
    Table t;
    std::vector<String> keys, names, skeys;
    MsgSensorsCfg sens;
    if (!parseNodeConfig(json, t, keys, names, sens, skeys)) {
        publishLog(HG_MASTER_ID, "Bảng kênh của ESP " + String(id) + " bị hỏng, giữ bảng cũ");
        return;
    }
    bool changed = !n.hasTable || n.table.rev != t.rev || n.keys != keys;
    bool sensChanged = !n.hasTable || n.sens.crc != sens.crc || n.skeys != skeys;
    n.table = t;
    n.keys = keys;
    n.names = names;
    n.sens = sens;
    n.skeys = skeys;
    n.hasTable = true;
    rebuildRoutes();
    saveConfigJson(id, json);
    saveIds();
    if (!changed && !sensChanged) return;
    Serial.printf("[cfg] ESP %u: %u thiết bị, %u cảm biến\n", id, t.n, sens.n);
    if (id == HG_MASTER_ID) applyLocalTable();
    else {
        if (changed) sendConfig(id);
        if (sensChanged) sendSensors(id);
    }
}

static void loadAll() {
    String ids = loadBlob("ids");
    for (unsigned int i = 0; i < ids.length(); i++) {
        uint8_t id = (uint8_t)ids[i];
        String json = loadBlob(("c" + String(id)).c_str());
        NodeInfo &n = nodes[id];
        if (json.length() && parseNodeConfig(json, n.table, n.keys, n.names, n.sens, n.skeys)) n.hasTable = true;
        String mk = "m" + String(id);
        if (prefs.getBytesLength(mk.c_str()) == 6) {
            prefs.getBytes(mk.c_str(), n.mac, 6);
            n.hasMac = true;
        }
    }
    rebuildRoutes();
    savedLocalStates = prefs.getUShort("s0", 0);
    applyLocalTable();
    String sch = loadBlob("sch");
    if (sch.length()) schedules.load(sch.c_str(), sch.length());
    String rul = loadBlob("rul");
    if (rul.length()) rules.load(rul.c_str(), rul.length());
    Serial.printf("[boot] đã đọc %u ESP, %u lịch hẹn, %u luật từ flash\n", (unsigned)nodes.size(), (unsigned)schedules.size(), (unsigned)rules.size());
}

// =============================================================
// Lệnh bật / tắt
// =============================================================
static void command(const String &key, bool on) {
    auto it = routes.find(key);
    if (it == routes.end()) {
        publishLog(HG_MASTER_ID, "Không có thiết bị \"" + key + "\" trong bảng kênh (chưa gán ESP / kênh?)");
        return;
    }
    Route r = it->second;
    if (r.node == HG_MASTER_ID) {
        uint8_t res = outputs.set(r.idx, on, 0);
        if (res != ACK_OK) publishLog(HG_MASTER_ID, key + ": kênh này không dùng được (thiếu PCA9685?)");
        return;
    }
    // Lệnh mới cho cùng thiết bị thay lệnh cũ đang chờ
    pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const Pending &p) { return p.key == key; }), pending.end());
    pending.push_back({nextCmdId++, key, r.node, r.idx, on, 0, millis(), false, 0});
}

static void pendingLoop() {
    uint32_t now = millis();
    for (auto it = pending.begin(); it != pending.end();) {
        Pending &p = *it;
        NodeInfo &n = nodes[p.node];
        if (!p.acked) {
            if ((int32_t)(now - p.nextAt) >= 0) {
                if (p.tries >= CMD_MAX_TRIES || !n.hasMac || !n.hasTable || !linkOk) {
                    // Không với tới ESP: app tự báo "không phản hồi" (có kèm "ESP đang mất kết nối")
                    Serial.printf("[cmd] %s: ESP %u không trả lời\n", p.key.c_str(), p.node);
                    it = pending.erase(it);
                    continue;
                }
                MsgCmd c = {p.id, n.table.rev, p.idx, (uint8_t)p.on};
                net.send(n.mac, MSG_CMD, p.node, &c, sizeof(c));
                p.tries++;
                p.nextAt = now + CMD_RETRY_MS * p.tries;
            }
        } else if ((int32_t)(now - p.ackAt) > (int32_t)STATE_WAIT_MS) {
            publishLog(p.node, p.key + ": đã nhận lệnh nhưng không báo xong (servo kẹt / mất điện servo?)");
            it = pending.erase(it);
            continue;
        }
        ++it;
    }
}

static bool hasPending(const String &key) {
    for (const auto &p : pending) if (p.key == key) return true;
    return false;
}

static void onLocalDone(uint8_t idx, bool on, uint32_t) {
    NodeInfo &n = nodes[HG_MASTER_ID];
    if (idx < n.keys.size()) publishState(n.keys[idx], on);
    statesSaveAt = millis() + 3000;  // lưu trạng thái sau 3 giây (gộp nhiều lần bấm)
}

// =============================================================
// Đèn cầu thang: chuyển cài đặt (hg/dev/<key>/attrs) xuống ESP cầu thang
// =============================================================
static uint16_t hhmm(const char *s, uint16_t def) {
    int h, m;
    if (!s || sscanf(s, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return def;
    return (uint16_t)(h * 60 + m);
}

/** Cài đặt từ app (JSON) -> gói nhị phân. Thiếu mục nào dùng mặc định giống STAIRS_DEFAULTS của app. */
static bool buildStairsCfg(const String &key, MsgStairsCfg &m) {
    auto r = routes.find(key);
    auto a = attrs.find(key);
    if (r == routes.end() || a == attrs.end() || r->second.node == HG_MASTER_ID) return false;
    const NodeInfo &n = nodes[r->second.node];
    if (!n.hasTable || r->second.idx >= n.table.n || n.table.e[r->second.idx].act != ACT_STAIRS) return false;
    JsonDocument d;
    if (deserializeJson(d, a->second) || !d.is<JsonObject>()) return false;
    m = {};
    m.idx = r->second.idx;
    StairsCfg &c = m.c;
    const char *fx = d["effect"] | "follow";
    const char *const FX[] = {"follow", "up", "down", "center", "all", "breathe"};
    for (uint8_t i = 0; i < 6; i++) if (!strcmp(fx, FX[i])) c.effect = i;
    c.brightness = constrain((int)(d["brightness"] | 80), 0, 100);
    c.speed = constrain((int)(d["speed"] | 90), 10, 2000);
    c.motion = (d["motion"] | true) ? 1 : 0;
    c.holdSec = constrain((int)(d["holdSec"] | 30), 5, 3600);
    c.timerMin = constrain((int)(d["timerMin"] | 0), 0, 1440);
    c.night = (d["night"] | true) ? 1 : 0;
    c.nightFrom = hhmm(d["nightFrom"] | "22:00", 22 * 60);
    c.nightTo = hhmm(d["nightTo"] | "06:00", 6 * 60);
    c.nightLevel = constrain((int)(d["nightLevel"] | 15), 0, 100);
    c.nightGuide = (d["nightGuide"] | true) ? 1 : 0;
    c.ambient = (d["ambient"] | false) ? 1 : 0;
    c.ambientLevel = constrain((int)(d["ambientLevel"] | 8), 0, 100);
    c.ambientUntil = hhmm(d["ambientUntil"] | "23:00", 23 * 60);
    c.lat100 = (int16_t)lroundf(schedules.lat() * 100);
    c.lon100 = (int16_t)lroundf(schedules.lon() * 100);
    c.tzMin = (int16_t)schedules.tzMin();
    m.crc = crc32Of(&m.c, sizeof(m.c));
    return true;
}

static void sendStairsCfg(const String &key) {
    MsgStairsCfg m;
    if (!linkOk || !buildStairsCfg(key, m)) return;
    NodeInfo &n = nodes[routes[key].node];
    if (!n.hasMac) return;
    net.send(n.mac, MSG_STAIRS_CFG, routes[key].node, &m, sizeof(m));
    n.stairsSentAt = millis();
}

/** ESP cầu thang báo đang giữ cài đặt nào + phần cứng có đủ không. */
static void onStairsInfo(uint8_t id, NodeInfo &n, const MsgStairsInfo &si) {
    if (!n.hasTable || si.idx >= n.keys.size()) return;
    const String &key = n.keys[si.idx];
    if (si.hw != n.stairsHw) {
        uint8_t old = n.stairsHw;
        n.stairsHw = si.hw;
        bool known = old != 0xFF;
        if (!(si.hw & (SI_DRV_PCA | SI_DRV_MCP)) && (!known || (old & (SI_DRV_PCA | SI_DRV_MCP))))
            publishLog(id, "Cầu thang: không thấy mạch PCA9685 / MCP23017 (kiểm tra dây SDA/SCL, nguồn 3V3)");
        if (!(si.hw & SI_SENS_BOTTOM) && (!known || (old & SI_SENS_BOTTOM)))
            publishLog(id, "Cầu thang: cảm biến DƯỚI (VL53L0X) không chạy - vẫn bật/tắt bằng app được");
        if (!(si.hw & SI_SENS_TOP) && (!known || (old & SI_SENS_TOP)))
            publishLog(id, "Cầu thang: cảm biến TRÊN (VL53L0X) không chạy - vẫn bật/tắt bằng app được");
    }
    MsgStairsCfg m;
    if (buildStairsCfg(key, m) && m.crc != si.cfgCrc && millis() - n.stairsSentAt > 2000) sendStairsCfg(key);
}

static void onDeviceEvent(NodeInfo &n, const MsgEvent &ev) {
    if (!n.hasTable || ev.idx >= n.keys.size() || ev.kind != EV_MOTION) return;
    JsonDocument d;
    d["kind"] = "motion";
    d["dir"] = ev.dir ? "down" : "up";
    publishJson(String(DEV) + n.keys[ev.idx] + "/event", d, false);
}

// =============================================================
// ESP phòng
// =============================================================
// =============================================================
// Cảm biến -> luật tự động + app
// -------------------------------------------------------------
// Giá trị: hg/sen/<key>/v  (giữ lại) {"v":[...], "ok":1}
// Sự kiện: hg/sen/<key>/ev (không giữ) {"ev":1|2|3}  (bấm / bấm đúp / giữ)
// Gửi lên máy chủ tối đa 1 lần / giây / cảm biến (giới hạn EMQX 10 tin/giây);
// luật thì chạy NGAY với mọi giá trị.
// =============================================================
static void publishSensor(const String &key, SenVal &s) {
    JsonDocument d;
    JsonArray arr = d["v"].to<JsonArray>();
    for (uint8_t k = 0; k < s.n; k++) {
        if (isnan(s.v[k])) arr.add(nullptr);
        else arr.add(roundf(s.v[k] * 100) / 100);
    }
    d["ok"] = 1;
    publishJson("hg/sen/" + key + "/v", d, true);
    s.pubAt = millis();
    s.dirty = false;
}

static void onSensorValue(const String &key, uint8_t kind, uint8_t count, const float v[3]) {
    if (!key.length()) return;
    if (kind == SK_EVENT) {
        uint8_t ev = (uint8_t)v[0];
        rules.onEvent(key, ev);
        JsonDocument d;
        d["ev"] = ev;
        publishJson("hg/sen/" + key + "/ev", d, false);
        return;
    }
    SenVal &s = senVals[key];
    s.n = min<uint8_t>(count, 3);
    for (uint8_t k = 0; k < 3; k++) s.v[k] = v[k];
    s.at = millis();
    rules.onSensor(key, s.n, s.v);
    if (millis() - s.pubAt >= 1000) publishSensor(key, s);
    else s.dirty = true;  // gửi ở sensorsLoop()
}

static void onLocalSensor(uint8_t idx, uint8_t kind, uint8_t count, const float v[3]) {
    NodeInfo &n = nodes[HG_MASTER_ID];
    if (idx < n.skeys.size()) onSensorValue(n.skeys[idx], kind, count, v);
}

static void sensorsLoop() {
    for (auto &kv : senVals) {
        if (kv.second.dirty && millis() - kv.second.pubAt >= 1000) publishSensor(kv.first, kv.second);
    }
}

// ----- Luật tự động: cầu nối sang phần còn lại của firmware -----
static int ruleState(const String &key) {
    auto it = published.find(key);
    return it == published.end() ? -1 : (it->second ? 1 : 0);
}

static bool ruleSensor(const String &key, uint8_t i, float &v) {
    auto it = senVals.find(key);
    if (it == senVals.end() || i >= it->second.n) return false;
    if (millis() - it->second.at > 15UL * 60 * 1000) return false;  // quá 15 phút không có tin: coi như không biết
    v = it->second.v[i];
    return true;
}

static std::map<String, uint32_t> ruleNotifyAt;
static void ruleNotify(const String &level, const String &title, const String &text, const String &ruleId) {
    // Mỗi luật tối đa 1 thông báo / 30 giây (chống dội tin khi cảm biến chập chờn)
    uint32_t now = millis();
    auto it = ruleNotifyAt.find(ruleId);
    if (it != ruleNotifyAt.end() && now - it->second < 30000) return;
    ruleNotifyAt[ruleId] = now;
    notify(level.c_str(), "rule", "rule:" + ruleId + ":" + String(now / 30000), title, text);
    const char *icon = level == "alarm" ? "🚨 " : level == "warn" ? "⚠️ " : "🔔 ";
    if (tg::configured() && tg::chatCount()) tg::send(0, String(icon) + "<b>" + esc(title) + "</b>" + (text.length() ? "\n" + esc(text) : "") + whenLine());
}

static void rememberMac(uint8_t id, const uint8_t mac[6]) {
    NodeInfo &n = nodes[id];
    if (n.hasMac && !memcmp(n.mac, mac, 6)) return;
    // ESP mới (thay ESP hỏng) dùng lại số cũ: nhận luôn, vì gói đã có chữ ký đúng khóa mạng
    memcpy(n.mac, mac, 6);
    n.hasMac = true;
    net.addPeer(mac);
    prefs.putBytes(("m" + String(id)).c_str(), mac, 6);
    Serial.printf("[link] ESP %u = %02X:%02X:%02X:%02X:%02X:%02X\n", id, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void markSeen(uint8_t id) {
    NodeInfo &n = nodes[id];
    n.lastSeen = millis();
    if (!n.online) {
        n.online = true;
        publishStatus(id, true);
        if (n.tgOffAlerted) {
            n.tgOffAlerted = false;
            // Tin "mất kết nối" chưa kịp gửi -> bỏ luôn, khỏi báo gì; đã gửi rồi -> báo "có lại" (gộp)
            if (!batchRemove(offBatch, id)) batchAdd(onBatch, id);
        }
    }
}

static void publishNodeHealth(uint8_t id) {
    NodeInfo &n = nodes[id];
    if (!n.hasHb) return;
    n.healthAt = millis();
    JsonDocument d;
    d["fw"] = String(n.hb.fw).substring(0, 11);
    d["up"] = n.hb.uptime;
    d["temp"] = n.hb.temp10 / 10.0f;
    d["heap"] = n.hb.heap;
    d["reset"] = resetText(n.hb.reset);
    d["tx"] = n.hb.txDbm;
    d["link"] = n.hb.linkPct;
    d["pca"] = (bool)(n.hb.flags & 1);
    d["hot"] = (bool)(n.hb.flags & 2);
    d["cfg"] = n.hasTable && n.hb.cfgRev == n.table.rev ? "ok" : "dang-gui";
    publishJson(nodeTopic(id, "health"), d, true);
}

/** "Tôi ở đây" cho các ESP phòng, 2 giây 1 lần (kể cả lúc đang tải bản cập nhật). */
static void beaconIfDue() {
    if (!linkOk || millis() - beaconAt < HG_BEACON_MS) return;
    beaconAt = millis();
    MsgBeacon b = {};
    b.wifiCh = net.channel();
    b.flags = mqtt.connected() ? 1 : 0;
    strncpy(b.fw, HG_FW_VERSION, sizeof(b.fw) - 1);
    net.send(nullptr, MSG_BEACON, HG_ANY_ID, &b, sizeof(b));
}

// =============================================================
// Cập nhật firmware qua mạng (OTA)
// -------------------------------------------------------------
// App gửi hg/node/<số>/ota {url, sha256, size, ver}. Trung tâm:
//   - chỉ tải từ HG_OTA_URL_PREFIX, kiểm tra SHA-256 + loại chip rồi mới cài;
//   - số 0 (chính nó): tải thẳng vào phân vùng dự phòng, cài xong khởi động bản mới;
//   - ESP phòng: tải file vào PSRAM, gửi từng mẩu 200 byte qua ESP-NOW (có ký + mã hóa),
//     ESP phòng tự kiểm SHA-256 lần nữa trước khi cài.
// Tiến độ báo app qua hg/node/<số>/update {stage, pct, msg}.
// Bản mới chạy lỗi -> tự quay về bản cũ (xem otaMarkValid trong hg_sys.h).
// =============================================================
static const uint16_t IMG_CHIP_S3 = 9, IMG_CHIP_C3 = 5;
static const uint32_t NODE_APP_MAX = 0x140000;   // phân vùng app của ESP phòng (default.csv: 1,25MB)
static const uint32_t OTA_ACK_MS = 300, OTA_BEGIN_ACK_MS = 1500, OTA_END_ACK_MS = 4000, OTA_BOOT_WAIT_MS = 90000;
static const uint8_t OTA_TRIES = 12;

enum OtaStage : uint8_t { OTA_IDLE, OTA_SEND_BEGIN, OTA_SEND_DATA, OTA_SEND_END, OTA_WAIT_BOOT };
struct OtaJob {
    OtaStage stage = OTA_IDLE;
    uint8_t node = 0;
    uint8_t *buf = nullptr;
    uint32_t size = 0, off = 0;
    uint8_t sha[32] = {0};
    char ver[12] = {0};
    bool waiting = false;
    uint32_t sentAt = 0;
    uint8_t tries = 0;
    int lastPct = -1;
};
static OtaJob job;

// Lệnh cập nhật từ app: ghi lại, làm ở loop() (không làm trong lúc đang đọc tin MQTT)
struct OtaRequest { bool due = false; uint8_t node = 0; String url, ver; uint32_t size = 0; uint8_t sha[32] = {0}; };
static OtaRequest otaReq;

static void publishOta(uint8_t node, const char *stage, int pct, const String &msg) {
    JsonDocument d;
    d["stage"] = stage;
    if (pct >= 0) d["pct"] = pct;
    if (msg.length()) d["msg"] = msg;
    publishJson(nodeTopic(node, "update"), d, false);
    Serial.printf("[ota] ESP %u: %s %d%% %s\n", node, stage, pct, msg.c_str());
    if (!strcmp(stage, "done")) {
        tg::alert(tg::AL_OTA, "ota" + String(node), "🆙 <b>Cập nhật xong</b>\n" + esc(nodeWhere(node)) + ": " + esc(msg) + whenLine());
        notify("info", "ota", "ota" + String(node), nodeLabel(node), msg);
    } else if (!strcmp(stage, "error")) {
        tg::alert(tg::AL_OTA, "otaerr" + String(node), "❌ <b>Cập nhật " + esc(nodeWhere(node)) + " lỗi</b>\n" + esc(msg) + whenLine());
        notify("warn", "ota", "otaerr" + String(node), "Cập nhật " + nodeLabel(node) + " lỗi", msg);
    }
}

static bool parseSha(const char *hex, uint8_t out[32]) {
    if (!hex || strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++) {
        char pair[3] = {hex[i * 2], hex[i * 2 + 1], 0};
        char *end = nullptr;
        long v = strtol(pair, &end, 16);
        if (*end) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

/** Loại chip ghi trong đầu file firmware (byte 12-13). 0xFFFF = không phải file firmware. */
static uint16_t imageChip(const uint8_t *head) { return head[0] == 0xE9 ? (uint16_t)(head[12] | (head[13] << 8)) : 0xFFFF; }

class Sha256 {
public:
    Sha256() {
        mbedtls_md_init(&ctx_);
        mbedtls_md_setup(&ctx_, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
        mbedtls_md_starts(&ctx_);
    }
    ~Sha256() { mbedtls_md_free(&ctx_); }
    void update(const uint8_t *p, size_t n) { mbedtls_md_update(&ctx_, p, n); }
    void finish(uint8_t out[32]) { mbedtls_md_finish(&ctx_, out); }
private:
    mbedtls_md_context_t ctx_;
};

/**
 * Tải file, đưa từng đoạn cho sink(dữ liệu, độ dài, vị trí). Kiểm tra dung lượng + SHA-256.
 * Trả về "" nếu ổn, ngược lại là lý do lỗi (dễ hiểu).
 */
static String download(uint8_t node, const String &url, uint32_t size, const uint8_t sha[32],
                       const std::function<bool(const uint8_t *, size_t, uint32_t)> &sink) {
    WiFiClientSecure client;
    client.setInsecure();  // không cần kiểm chứng chỉ: file sai 1 bit là SHA-256 khác -> không cài
    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setTimeout(15000);
    esp_task_wdt_reset();
    if (!http.begin(client, url)) return "Địa chỉ file lỗi";
    int code = http.GET();
    esp_task_wdt_reset();
    if (code != 200) {
        http.end();
        return "Không tải được file (mã " + String(code) + ")";
    }
    int len = http.getSize();
    if (len > 0 && (uint32_t)len != size) {
        http.end();
        return "Dung lượng file không khớp (app đang dùng danh sách cũ? tải lại trang)";
    }
    WiFiClient *s = http.getStreamPtr();
    Sha256 hash;
    static uint8_t chunk[4096];
    uint32_t got = 0, lastData = millis();
    int lastPct = -1;
    while (got < size) {
        esp_task_wdt_reset();
        beaconIfDue();  // ESP phòng khỏi tưởng mất trung tâm
        size_t avail = s->available();
        if (!avail) {
            if (!s->connected() || millis() - lastData > 15000) {
                http.end();
                return "Mất kết nối khi đang tải";
            }
            delay(5);
            continue;
        }
        size_t want = std::min<size_t>(std::min<size_t>(avail, sizeof(chunk)), size - got);
        int n = s->readBytes(chunk, want);
        if (n <= 0) continue;
        lastData = millis();
        hash.update(chunk, n);
        if (!sink(chunk, n, got)) {
            http.end();
            return "";  // sink tự báo lỗi
        }
        got += n;
        int pct = (int)((uint64_t)got * 100 / size);
        if (pct / 10 != lastPct / 10) {
            lastPct = pct;
            publishOta(node, "download", pct, "");
            mqtt.loop();
        }
    }
    http.end();
    uint8_t digest[32];
    hash.finish(digest);
    if (memcmp(digest, sha, 32)) return "File tải về bị hỏng (sai mã SHA-256), không cài";
    return "";
}

static void reboot();

/** Cập nhật chính ESP trung tâm. */
static void otaSelf(const OtaRequest &r) {
    if (!Update.begin(r.size, U_FLASH)) {
        publishOta(HG_MASTER_ID, "error", -1, "Không đủ chỗ trong flash cho bản mới");
        return;
    }
    String sinkErr;
    String err = download(HG_MASTER_ID, r.url, r.size, r.sha, [&](const uint8_t *p, size_t n, uint32_t at) {
        if (at == 0 && n >= 16 && imageChip(p) != IMG_CHIP_S3) {
            sinkErr = "File này không phải firmware ESP trung tâm (ESP32-S3)";
            return false;
        }
        if (Update.write(const_cast<uint8_t *>(p), n) != n) {
            sinkErr = String("Ghi flash lỗi: ") + Update.errorString();
            return false;
        }
        return true;
    });
    if (sinkErr.length()) err = sinkErr;
    if (err.length()) {
        Update.abort();
        publishOta(HG_MASTER_ID, "error", -1, err);
        return;
    }
    if (!Update.end(true)) {
        publishOta(HG_MASTER_ID, "error", -1, String("Cài bản mới lỗi: ") + Update.errorString());
        return;
    }
    publishOta(HG_MASTER_ID, "reboot", 100, "Đã cài bản " + r.ver + ", đang khởi động lại");
    for (int i = 0; i < 10; i++) { mqtt.loop(); delay(50); }  // cho tin kịp đi
    reboot();
}

static void otaSend() {
    NodeInfo &n = nodes[job.node];
    switch (job.stage) {
        case OTA_SEND_BEGIN: {
            MsgOtaBegin b = {};
            b.size = job.size;
            memcpy(b.sha, job.sha, 32);
            memcpy(b.ver, job.ver, sizeof(b.ver));
            net.send(n.mac, MSG_OTA_BEGIN, job.node, &b, sizeof(b));
            break;
        }
        case OTA_SEND_DATA: {
            MsgOtaData d;
            d.off = job.off;
            uint16_t len = (uint16_t)std::min<uint32_t>(HG_OTA_CHUNK, job.size - job.off);
            memcpy(d.data, job.buf + job.off, len);
            net.send(n.mac, MSG_OTA_DATA, job.node, &d, 4 + len);
            break;
        }
        case OTA_SEND_END:
            net.send(n.mac, MSG_OTA_END, job.node, nullptr, 0);
            break;
        default:
            return;
    }
    job.waiting = true;
    job.sentAt = millis();
}

static void otaFinish(const char *stage, const String &msg) {
    if (job.stage == OTA_IDLE) return;
    uint8_t id = job.node;
    bool ok = !strcmp(stage, "done");
    if (!ok && job.stage != OTA_WAIT_BOOT && nodes[id].hasMac) net.send(nodes[id].mac, MSG_OTA_ABORT, id, nullptr, 0);
    free(job.buf);
    job = OtaJob();
    publishOta(id, stage, ok ? 100 : -1, msg);
}

/** Cập nhật 1 ESP phòng: tải file vào PSRAM rồi chuyển sang gửi từng mẩu (otaLoop). */
static void otaNodeStart(const OtaRequest &r) {
    NodeInfo &n = nodes[r.node];
    if (!n.hasMac) return publishOta(r.node, "error", -1, "ESP này chưa từng vào mạng");
    if (!n.online) return publishOta(r.node, "error", -1, "ESP này đang mất kết nối");
    if (r.size > NODE_APP_MAX) return publishOta(r.node, "error", -1, "File quá lớn cho ESP phòng");
    uint8_t *buf = (uint8_t *)ps_malloc(r.size);
    if (!buf) return publishOta(r.node, "error", -1, "ESP trung tâm hết bộ nhớ");
    String err = download(r.node, r.url, r.size, r.sha, [&](const uint8_t *p, size_t len, uint32_t at) {
        memcpy(buf + at, p, len);
        return true;
    });
    if (!err.length() && imageChip(buf) != IMG_CHIP_C3) err = "File này không phải firmware ESP phòng (ESP32-C3)";
    if (err.length()) {
        free(buf);
        publishOta(r.node, "error", -1, err);
        return;
    }
    job = OtaJob();
    job.stage = OTA_SEND_BEGIN;
    job.node = r.node;
    job.buf = buf;
    job.size = r.size;
    memcpy(job.sha, r.sha, 32);
    strncpy(job.ver, r.ver.c_str(), sizeof(job.ver) - 1);
    publishOta(r.node, "send", 0, "Đang gửi xuống ESP");
    otaSend();
}

static void otaOnAck(uint8_t from, const MsgOtaAck &a) {
    if (job.stage == OTA_IDLE || job.stage == OTA_WAIT_BOOT || from != job.node) return;
    uint8_t expect = job.stage == OTA_SEND_BEGIN ? MSG_OTA_BEGIN : job.stage == OTA_SEND_DATA ? MSG_OTA_DATA : MSG_OTA_END;
    if (a.stage != expect) return;  // trả lời muộn cho gói cũ
    if (a.result == OTA_OK || a.result == OTA_RESEND) {
        if (job.stage == OTA_SEND_BEGIN) {
            job.stage = OTA_SEND_DATA;
            job.off = 0;
        } else if (job.stage == OTA_SEND_DATA) {
            // Trả lời trùng cho mẩu đang chờ -> bỏ qua (tránh gửi đôi)
            if (a.result == OTA_OK && a.next <= job.off) return;
            job.off = std::min<uint32_t>(a.next, job.size);
            if (job.off >= job.size) job.stage = OTA_SEND_END;
            int pct = (int)((uint64_t)job.off * 100 / job.size);
            if (pct / 5 != job.lastPct / 5) {
                job.lastPct = pct;
                publishOta(job.node, "send", pct, "");
            }
        } else {
            job.stage = OTA_WAIT_BOOT;
            job.waiting = false;
            job.sentAt = millis();
            publishOta(job.node, "reboot", 100, "ESP đã cài xong, đang khởi động bản mới");
            return;
        }
        job.tries = 0;
        otaSend();
        return;
    }
    const char *why = a.result == OTA_ERR_HASH ? "ESP phòng thấy file bị hỏng (sai SHA-256), không cài"
        : a.result == OTA_ERR_SIZE ? "File quá lớn cho ESP phòng"
        : a.result == OTA_ERR_FLASH ? "ESP phòng ghi flash lỗi / file không phải firmware"
        : "ESP phòng báo sai thứ tự (thử lại)";
    otaFinish("error", why);
}

/** ESP phòng báo heartbeat: xem đã chạy bản mới chưa. */
static void otaOnHeartbeat(uint8_t id, const MsgHeartbeat &hb) {
    if (job.stage != OTA_WAIT_BOOT || id != job.node) return;
    if (!strncmp(hb.fw, job.ver, sizeof(hb.fw))) otaFinish("done", "Đã lên bản " + String(job.ver));
    else if (hb.uptime < 120) otaFinish("error", "ESP đã tự quay về bản cũ " + String(hb.fw).substring(0, 11) + " (bản mới chạy không ổn)");
}

static void otaLoop() {
    if (otaReq.due) {
        otaReq.due = false;
        tg::pause(true);  // nhường bộ nhớ cho việc tải file
        if (otaReq.node == HG_MASTER_ID) otaSelf(otaReq);
        else otaNodeStart(otaReq);
        tg::pause(false);
        otaReq = OtaRequest();
    }
    if (job.stage == OTA_IDLE) return;
    uint32_t now = millis();
    if (job.stage == OTA_WAIT_BOOT) {
        if (now - job.sentAt > OTA_BOOT_WAIT_MS) otaFinish("error", "ESP không báo lại sau khi cài (đang mất kết nối?)");
        return;
    }
    uint32_t wait = job.stage == OTA_SEND_END ? OTA_END_ACK_MS : job.stage == OTA_SEND_BEGIN ? OTA_BEGIN_ACK_MS : OTA_ACK_MS;
    if (!job.waiting || now - job.sentAt < wait) return;
    if (++job.tries > OTA_TRIES) {
        if (job.stage == OTA_SEND_END) {
            // Có thể ESP đã cài xong và khởi động lại nên không kịp trả lời: chờ nó báo phiên bản
            job.stage = OTA_WAIT_BOOT;
            job.sentAt = now;
            return;
        }
        otaFinish("error", "ESP không trả lời (sóng yếu / đang mất kết nối?)");
        return;
    }
    otaSend();
}

static void handleOtaCmd(uint8_t id, const uint8_t *payload, unsigned int len) {
    JsonDocument d;
    if (deserializeJson(d, payload, len)) return;
    OtaRequest r;
    r.node = id;
    r.url = d["url"] | "";
    r.ver = d["ver"] | "";
    r.size = d["size"] | 0;
    if (!r.url.startsWith(HG_OTA_URL_PREFIX) || r.url.indexOf("..") >= 0) return publishOta(id, "error", -1, "Địa chỉ file không được phép");
    if (!parseSha(d["sha256"] | "", r.sha) || !r.size || !r.ver.length() || r.ver.length() > 11) return publishOta(id, "error", -1, "Thông tin bản cập nhật bị thiếu");
    if (otaReq.due || job.stage != OTA_IDLE) return publishOta(id, "error", -1, "Đang cập nhật ESP " + String(otaReq.due ? otaReq.node : job.node) + ", chờ xong rồi thử lại");
    if (id != HG_MASTER_ID && !nodes.count(id)) return publishOta(id, "error", -1, "Không có ESP số này");
    publishOta(id, "download", 0, "Đang tải bản " + r.ver);
    r.due = true;
    otaReq = r;
}

static void handlePacket(const Packet &p) {
    uint8_t id = p.h.from;
    if (id == HG_MASTER_ID) return;  // có 2 ESP trung tâm? bỏ qua
    NodeInfo &n = nodes[id];

    switch (p.h.type) {
        case MSG_HELLO: {
            rememberMac(id, p.mac);
            markSeen(id);
            n.bootReported = false;  // ESP vừa khởi động: heartbeat đầu sẽ cho biết vì sao
            if (n.hasTable) sendConfig(id);
            n.sensKnown = false;
            if (n.sens.n) sendSensors(id);
            Serial.printf("[link] ESP %u vào mạng\n", id);
            break;
        }
        case MSG_SENSOR: {
            if (p.h.len < offsetof(MsgSensor, v) + sizeof(float)) break;
            MsgSensor m = {};
            memcpy(&m, p.data, min<size_t>(p.h.len, sizeof(m)));
            markSeen(id);
            if (m.idx < n.skeys.size()) onSensorValue(n.skeys[m.idx], m.kind, min<uint8_t>(m.count, 3), m.v);
            break;
        }
        case MSG_SENSOR_INFO: {
            if (p.h.len < sizeof(MsgSensorInfo)) break;
            MsgSensorInfo si;
            memcpy(&si, p.data, sizeof(si));
            markSeen(id);
            n.sensKnown = true;
            n.sensCrc = si.crc;
            if (n.sensOk != si.ok) {
                // Cảm biến hỏng / có lại -> app hiện "chưa đọc được" (giữ giá trị cũ, chỉ đổi cờ ok)
                for (size_t i = 0; i < n.skeys.size(); i++) {
                    bool was = n.sensOk & (1 << i), now = si.ok & (1 << i);
                    if (was && !now) {
                        JsonDocument d;
                        d["ok"] = 0;
                        publishJson("hg/sen/" + n.skeys[i] + "/v", d, true);
                        senVals.erase(n.skeys[i]);
                    }
                }
                n.sensOk = si.ok;
            }
            if (n.hasTable && si.crc != n.sens.crc && millis() - n.sensSentAt > 3000) sendSensors(id);
            break;
        }
        case MSG_HEARTBEAT: {
            if (p.h.len < sizeof(MsgHeartbeat)) break;
            memcpy(&n.hb, p.data, sizeof(MsgHeartbeat));
            n.hasHb = true;
            rememberMac(id, p.mac);
            markSeen(id);
            otaOnHeartbeat(id, n.hb);
            float t = n.hb.temp10 / 10.0f;
            publishTemp(id, t);
            if (!n.bootReported) {
                n.bootReported = true;
                if (isBadReset(n.hb.reset)) publishLog(id, String("Vừa khởi động lại do ") + resetText(n.hb.reset) + resetAdvice(n.hb.reset));
                publishNodeHealth(id);
            }
            if (!n.healthAt || millis() - n.healthAt > HG_HEALTH_MS) publishNodeHealth(id);
            if (t >= HG_TEMP_WARN && (!n.hotWarnAt || millis() - n.hotWarnAt > 600000)) {
                n.hotWarnAt = millis();
                publishLog(id, "Chip đang nóng " + String(t, 1) + "°C - kiểm tra chỗ đặt ESP có thoáng không", tg::AL_HOT);
            }
            if (n.hasTable) {
                if (n.hb.cfgRev != n.table.rev) {
                    if (millis() - n.cfgSentAt > 2000) sendConfig(id);
                } else {
                    // Đồng bộ trạng thái (vd ESP vừa khởi động lại): chỉ báo cái khác với app
                    for (size_t i = 0; i < n.keys.size(); i++) {
                        bool on = n.hb.states & (1u << i);
                        const String &key = n.keys[i];
                        if (hasPending(key)) continue;
                        auto it = published.find(key);
                        if (it == published.end() || it->second != on) publishState(key, on);
                    }
                }
            }
            break;
        }
        case MSG_ACK: {
            if (p.h.len < sizeof(MsgAck)) break;
            MsgAck a;
            memcpy(&a, p.data, sizeof(a));
            markSeen(id);
            for (auto it = pending.begin(); it != pending.end(); ++it) {
                if (it->id != a.id) continue;
                if (a.result == ACK_OK) {
                    if (!it->acked) { it->acked = true; it->ackAt = millis(); }
                } else if (a.result == ACK_STALE_CONFIG) {
                    sendConfig(id);                      // gửi lại bảng rồi thử lại lệnh
                    it->nextAt = millis() + 300;
                } else {
                    publishLog(id, it->key + (a.result == ACK_UNSUPPORTED
                        ? ": ESP này chưa điều khiển được loại thiết bị / kênh này"
                        : ": sai dòng bảng kênh"));
                    pending.erase(it);
                }
                break;
            }
            break;
        }
        case MSG_STATE: {
            if (p.h.len < sizeof(MsgState)) break;
            MsgState s;
            memcpy(&s, p.data, sizeof(s));
            markSeen(id);
            if (n.hasTable && s.rev == n.table.rev && s.idx < n.keys.size()) publishState(n.keys[s.idx], s.on);
            pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const Pending &x) { return x.id == s.id && s.id; }), pending.end());
            break;
        }
        case MSG_LOG: {
            String text = toStr(p.data, strnlen((const char *)p.data, p.h.len));
            markSeen(id);
            publishLog(id, text);
            break;
        }
        case MSG_STAIRS_INFO: {
            if (p.h.len < sizeof(MsgStairsInfo)) break;
            MsgStairsInfo si;
            memcpy(&si, p.data, sizeof(si));
            markSeen(id);
            onStairsInfo(id, n, si);
            break;
        }
        case MSG_EVENT: {
            if (p.h.len < sizeof(MsgEvent)) break;
            MsgEvent ev;
            memcpy(&ev, p.data, sizeof(ev));
            markSeen(id);
            onDeviceEvent(n, ev);
            break;
        }
        case MSG_OTA_ACK: {
            if (p.h.len < sizeof(MsgOtaAck)) break;
            MsgOtaAck a;
            memcpy(&a, p.data, sizeof(a));
            markSeen(id);
            otaOnAck(id, a);
            break;
        }
        default:
            break;
    }
}

static void nodesLoop() {
    for (auto &kv : nodes) {
        uint8_t id = kv.first;
        NodeInfo &n = kv.second;
        if (id == HG_MASTER_ID) continue;
        if (n.online && millis() - n.lastSeen > HG_NODE_TIMEOUT_MS) {
            n.online = false;
            publishStatus(id, false);
            Serial.printf("[link] ESP %u mất kết nối\n", id);
        }
        // Báo Telegram khi mất hẳn 2 phút (khởi động lại / cập nhật thì khỏi làm phiền)
        if (!n.online && n.hasMac && !n.tgOffAlerted && millis() - n.lastSeen > 120000 && !(job.stage != OTA_IDLE && job.node == id)) {
            n.tgOffAlerted = true;
            batchAdd(offBatch, id);  // gửi gộp ở flushLinkBatches()
        }
        if (n.online && n.hasTable && n.hasHb && n.hb.cfgRev != n.table.rev && millis() - n.cfgSentAt > CONFIG_RETRY_MS) sendConfig(id);
        // ESP chưa báo đang giữ danh sách cảm biến (bản cũ / mất gói): nhắc lại mỗi 30 giây
        if (n.online && n.hasTable && n.sens.n && !n.sensKnown && millis() - n.sensSentAt > 30000) sendSensors(id);
    }
}

// =============================================================
// Bot Telegram: hiểu lệnh + trả lời (phần nói chuyện với Telegram ở telegram.cpp)
// -------------------------------------------------------------
// Lệnh (gõ có dấu / không dấu đều được, hoặc bấm nút):
//   /menu  /trangthai  /den (bảng nút bật tắt từng đèn)  /tathet
//   "bật đèn ngủ", "tắt đèn phòng thờ", "tắt hết"
// Bấm bật/tắt -> chờ ESP báo XONG thật mới trả lời "Đã bật" (giống app).
// =============================================================
static const uint32_t TG_WAIT_MS = 9000;
static uint32_t tgLightsAt = 0, mqttDownSince = 0;
static std::map<int64_t, uint32_t> tgStrangerAt;  // người lạ nhắn: chỉ trả lời 1 lần / 10 phút

static void publishTgStatus() {
    JsonDocument d;
    d["on"] = tg::configured();
    d["bot"] = tg::botName();
    d["ok"] = tg::online();
    d["chats"] = tg::chatCount();
    String code = tg::pairingCode();
    if (code.length()) d["pair"] = code;  // chỉ app (đã đăng nhập MQTT) thấy mã này
    d["alerts"] = tg::alerts();
    d["lh"] = tg::lightHours();
    String e = tg::lastError();
    if (e.length()) d["err"] = e;
    publishJson(nodeTopic(HG_MASTER_ID, "tg"), d, true);  // KHÔNG bao giờ có mã bot trong đây
}

static const char *const TG_MENU =
    "{\"inline_keyboard\":[[{\"text\":\"📊 Trạng thái\",\"callback_data\":\"st\"},{\"text\":\"💡 Bật/tắt đèn\",\"callback_data\":\"dv\"}],"
    "[{\"text\":\"⚫ Tắt hết\",\"callback_data\":\"off\"}]]}";

static String tgHelp() {
    return "🏠 <b>HomeGlass</b> · bot riêng của nhà bạn\n\n"
           "Bấm nút bên dưới, hoặc gõ:\n"
           "• <i>bật đèn ngủ</i> / <i>tắt đèn phòng thờ</i>\n"
           "• <i>tắt hết</i> · <i>trạng thái</i> · <i>đèn</i>\n\n"
           "Bot báo ngay khi ESP mất kết nối, quá nóng, có lỗi, cập nhật xong.";
}

static String tgStatusText() {
    String c = clockText();
    String s = "📊 <b>Nhà" + (c.length() ? " lúc " + c : String("")) + "</b>\n";
    String onList;
    int nOn = 0;
    for (auto &kv : published) {
        if (!kv.second || !routes.count(kv.first)) continue;
        nOn++;
        if (nOn <= 12) onList += (onList.length() ? ", " : "") + esc(nameOf(kv.first));
    }
    s += nOn ? "💡 Đang bật " + String(nOn) + ": " + onList + (nOn > 12 ? "…" : "") : String("💡 Tất cả đèn đang tắt");
    s += "\n📡 " + String(mqtt.connected() ? "✅" : "⚠️") + " Trung tâm " + String(chipTemp(), 0) + "°" +
         (mqtt.connected() ? "" : " (mất máy chủ MQTT)");
    for (auto &kv : nodes) {
        if (kv.first == HG_MASTER_ID || !kv.second.hasMac) continue;
        const NodeInfo &n = kv.second;
        s += " · " + String(n.online ? "✅ " : "📴 ") + nodeLabel(kv.first) +
             (n.online && n.hasHb ? " " + String(n.hb.temp10 / 10.0f, 0) + "°" : "");
    }
    return s;
}

/** Gửi các tin "mất kết nối" / "có lại" đã gộp (20 giây sau tin đầu tiên của đợt). */
static void flushLinkBatches() {
    uint32_t now = millis();
    if (!offBatch.ids.empty() && now - offBatch.at > 20000) {
        const auto &ids = offBatch.ids;
        String keys, list, title, text;
        for (uint8_t id : ids) {
            keys += String(id) + ",";
            list += (list.length() ? ", " : "") + nodeWhere(id);
        }
        if (ids.size() == 1) {
            String r = roomsOf(ids[0]);
            title = nodeLabel(ids[0]) + " mất kết nối";
            text = "📴 <b>" + esc(title) + "</b>\n" + (r.length() ? esc(r) + " · " : String("")) + "hơn 2 phút\nMất điện? Quá xa trung tâm?";
        } else {
            title = String(ids.size()) + " ESP mất kết nối";
            text = "📴 <b>" + title + "</b>\n" + esc(list) + "\nMất cùng lúc: có thể mất điện chung?";
        }
        tg::alert(tg::AL_OFFLINE, "off:" + keys, text + whenLine());
        notify("warn", "offline", "off:" + keys, title, ids.size() == 1 ? String("Mất kết nối hơn 2 phút") : list);
        offBatch.ids.clear();
    }
    if (!onBatch.ids.empty() && now - onBatch.at > 20000) {
        const auto &ids = onBatch.ids;
        String keys, list, title, text;
        for (uint8_t id : ids) {
            keys += String(id) + ",";
            list += (list.length() ? ", " : "") + nodeWhere(id);
        }
        String c = clockText();
        if (ids.size() == 1) {
            String r = roomsOf(ids[0]);
            title = nodeLabel(ids[0]) + " đã kết nối lại";
            text = "✅ <b>" + esc(title) + "</b>" + (r.length() ? " · " + esc(r) : String("")) + (c.length() ? " · <i>" + c + "</i>" : String(""));
        } else {
            title = String(ids.size()) + " ESP đã kết nối lại";
            text = "✅ <b>" + title + "</b>\n" + esc(list) + whenLine();
        }
        tg::alert(tg::AL_OFFLINE, "on:" + keys, text);
        notify("info", "online", "on:" + keys, title, ids.size() == 1 ? String("Đã kết nối lại") : list);
        onBatch.ids.clear();
    }
}

/** Bảng nút: mỗi thiết bị 1 nút, bấm = đảo bật/tắt. */
static String tgDevicesMarkup(const std::vector<String> &keys) {
    JsonDocument d;
    JsonArray rows = d["inline_keyboard"].to<JsonArray>();
    for (const String &key : keys) {
        auto it = published.find(key);
        bool on = it != published.end() && it->second;
        JsonArray row = rows.add<JsonArray>();
        JsonObject b = row.add<JsonObject>();
        b["text"] = String(on ? "💡 " : "⚫ ") + nameOf(key) + (on ? "  · đang bật" : "");
        b["callback_data"] = ("t:" + key).substring(0, 64);
    }
    String out;
    serializeJson(d, out);
    return out;
}

static std::vector<String> allKeys() {
    std::vector<String> out;
    for (auto &kv : nodes)
        for (const String &k : kv.second.keys) out.push_back(k);
    return out;
}

/** Tìm thiết bị theo lời (không dấu): mọi chữ trong câu phải có trong tên. */
static std::vector<String> tgFind(const String &query) {
    std::vector<String> words, hit, exact;
    String q = tg::fold(query);
    for (int a = 0, b; a < (int)q.length(); a = b + 1) {
        b = q.indexOf(' ', a);
        if (b < 0) b = q.length();
        String w = q.substring(a, b);
        if (w.length() && w != "den" && w != "cai" && w != "o") words.push_back(w);  // "đèn" có trong mọi tên: bỏ
    }
    for (const String &key : allKeys()) {
        String hay = " " + tg::fold(nameOf(key) + " " + key) + " ";
        bool all = !words.empty();
        for (const String &w : words) if (hay.indexOf(" " + w) < 0) { all = false; break; }
        if (!all) continue;
        hit.push_back(key);
        if (tg::fold(nameOf(key)) == q || tg::fold(nameOf(key)) == "den " + q) exact.push_back(key);
    }
    return exact.size() == 1 ? exact : hit;
}

static void tgSwitch(int64_t chat, const String &key, bool on) {
    auto r = routes.find(key);
    if (r == routes.end()) return tg::send(chat, "⚠️ <b>" + esc(nameOf(key)) + "</b> chưa gán ESP / kênh trong app");
    if (r->second.node != HG_MASTER_ID && !nodes[r->second.node].online) {
        return tg::send(chat, "📴 <b>" + esc(nameOf(key)) + "</b>: " + esc(nodeWhere(r->second.node)) + " đang mất kết nối");
    }
    auto it = published.find(key);
    if (it != published.end() && it->second == on) return tg::send(chat, String(on ? "💡 <b>" : "⚫ <b>") + esc(nameOf(key)) + "</b> đã " + (on ? "bật" : "tắt") + " sẵn rồi");
    tgWait[key] = {chat, on, millis()};
    command(key, on);
}

static void tgAllOff(int64_t chat) {
    int n = 0;
    for (auto &kv : published) {
        if (!kv.second || !routes.count(kv.first)) continue;
        command(kv.first, false);
        n++;
    }
    tg::send(chat, n ? "⚫ Đang tắt <b>" + String(n) + " thiết bị</b>…" : String("⚫ Tất cả đã tắt sẵn rồi"));
}

static void handleTg(const tg::In &in) {
    // ----- Bấm nút -----
    if (in.cbId.length()) {
        if (!tg::allowed(in.chat)) return tg::answer(in.cbId, "Bạn chưa được phép điều khiển nhà này");
        const String &d = in.cbData;
        if (d == "st") { tg::answer(in.cbId, ""); return tg::send(in.chat, tgStatusText(), TG_MENU); }
        if (d == "dv") { tg::answer(in.cbId, ""); return tg::send(in.chat, "Bấm để bật / tắt:", tgDevicesMarkup(allKeys())); }
        if (d == "off") { tg::answer(in.cbId, "Đang tắt hết…"); return tgAllOff(in.chat); }
        if (d.startsWith("t:")) {
            String key = d.substring(2);
            auto it = published.find(key);
            bool on = !(it != published.end() && it->second);
            tg::answer(in.cbId, String(on ? "Đang bật " : "Đang tắt ") + nameOf(key) + "…");
            return tgSwitch(in.chat, key, on);
        }
        if (d.startsWith("f:")) {  // nút "Tắt luôn" (nhắc đèn bật quá lâu): luôn TẮT, không đảo
            String key = d.substring(2);
            tg::answer(in.cbId, "Đang tắt " + nameOf(key) + "…");
            return tgSwitch(in.chat, key, false);
        }
        if (d.startsWith("k:")) {  // nút "Để nguyên": thôi nhắc đèn này cho tới khi nó được tắt
            lightsKeep.insert(d.substring(2));
            return tg::answer(in.cbId, "Được, không nhắc đèn này nữa (tới lần tắt sau)");
        }
        return tg::answer(in.cbId, "");
    }

    // ----- Tin nhắn chữ -----
    String text = in.text;
    text.trim();
    if (text.startsWith("/")) {  // "/bat@ten_bot den ngu" -> "bat den ngu"
        int at = text.indexOf('@'), sp = text.indexOf(' ');
        if (at > 0 && (sp < 0 || at < sp)) text = text.substring(0, at) + (sp > 0 ? text.substring(sp) : "");
        text = text.substring(1);
    }
    String f = tg::fold(text);

    // Ghép nối: "/start 1234" (bấm link trong app) hoặc gõ đúng 4 số
    String code = tg::pairingCode();
    if (code.length() && (f == "start " + code || f == code)) {
        if (!tg::addChat(in.chat)) return tg::send(in.chat, "⚠️ Đã đủ <b>" + String(tg::MAX_CHATS) + " người</b>. Gỡ bớt trong app rồi thử lại.");
        tg::stopPairing();
        tg::send(in.chat, "✅ <b>Đã kết nối" + (in.from.length() ? ", chào " + esc(in.from) : String("")) + "!</b>\n\n" + tgHelp(), TG_MENU);
        return;
    }
    if (!tg::allowed(in.chat)) {
        uint32_t &last = tgStrangerAt[in.chat];
        if (!last || millis() - last > 600000) {
            last = millis();
            tg::send(in.chat, "🔒 <b>Bot riêng của 1 ngôi nhà</b>\nMuốn dùng: mở app HomeGlass → Cài đặt → Telegram → Kết nối điện thoại.");
        }
        if (tgStrangerAt.size() > 32) tgStrangerAt.clear();
        return;
    }

    if (f == "start" || f == "menu" || f == "help" || f == "tro giup" || f == "trogiup") return tg::send(in.chat, tgHelp(), TG_MENU);
    if (f == "trangthai" || f == "trang thai" || f == "status" || f == "tinh hinh") return tg::send(in.chat, tgStatusText(), TG_MENU);
    if (f == "den" || f == "thiet bi" || f == "thietbi" || f == "devices") return tg::send(in.chat, "Bấm để bật / tắt:", tgDevicesMarkup(allKeys()));
    if (f == "tathet" || f == "tat het" || f == "tat tat ca" || f == "tat ca tat" || f == "tat het den") return tgAllOff(in.chat);

    bool on = f.startsWith("bat ") || f.startsWith("mo ");
    bool off = f.startsWith("tat ");
    if (on || off) {
        std::vector<String> found = tgFind(f.substring(f.indexOf(' ') + 1));
        if (found.size() == 1) return tgSwitch(in.chat, found[0], on);
        if (found.size() > 1) return tg::send(in.chat, "Có <b>" + String(found.size()) + " thiết bị</b> trùng tên, bấm chọn:", tgDevicesMarkup(found));
        return tg::send(in.chat, "🤔 Không thấy thiết bị đó. Bấm để chọn:", tgDevicesMarkup(allKeys()));
    }
    tg::send(in.chat, "🤔 Mình chưa hiểu. Thử: <i>bật đèn ngủ</i>, <i>tắt hết</i>, <i>trạng thái</i>.", TG_MENU);
}

static void handleTgCmd(const uint8_t *payload, unsigned int len) {
    JsonDocument d;
    if (deserializeJson(d, payload, len)) return;
    String cmd = d["cmd"] | "";
    if (cmd == "token") {
        String tok = d["token"] | "";
        tok.trim();
        // Dạng mã BotFather: 123456789:ABC-xyz_...
        int colon = tok.indexOf(':');
        bool ok = colon > 3 && tok.length() > 30 && tok.length() < 100;
        for (unsigned int i = 0; ok && i < tok.length(); i++) {
            char c = tok[i];
            ok = isAlphaNumeric(c) || c == ':' || c == '_' || c == '-';
        }
        if (!ok) return publishLog(HG_MASTER_ID, "Mã bot Telegram không đúng dạng (phải giống 123456789:ABC...)");
        tg::setToken(tok);
    } else if (cmd == "pair") {
        if (!tg::configured()) return;
        tg::startPairing();
    } else if (cmd == "unpair") {
        tg::clearChats();
    } else if (cmd == "test") {
        tg::send(0, "🔔 <b>Tin thử từ HomeGlass</b>\nBot đang chạy tốt!" + whenLine(), TG_MENU);
    } else if (cmd == "alerts") {
        tg::setAlerts(d["alerts"] | (uint32_t)tg::AL_DEFAULT, (uint8_t)constrain((int)(d["lh"] | 0), 0, 24));
    } else if (cmd == "remove") {
        tg::removeBot();
    }
    publishTgStatus();
}

static void telegramLoop() {
    tg::In in;
    for (int i = 0; i < 4 && tg::poll(in); i++) handleTg(in);

    uint32_t now = millis();
    // Lệnh từ Telegram mà ESP không báo xong
    for (auto it = tgWait.begin(); it != tgWait.end();) {
        if (now - it->second.at > TG_WAIT_MS) {
            tg::send(it->second.chat, "⚠️ <b>" + esc(nameOf(it->first)) + " không phản hồi</b>\nServo kẹt? ESP mất kết nối?");
            it = tgWait.erase(it);
        } else {
            ++it;
        }
    }
    // Mỗi phút: nhắc đèn bật quá lâu + báo mất máy chủ MQTT lâu
    if (now - tgLightsAt > 60000) {
        tgLightsAt = now;
        uint8_t h = tg::lightHours();
        if (h) {
            for (auto &kv : onSince) {
                if (now - kv.second < (uint32_t)h * 3600000UL) continue;
                if (lightsKeep.count(kv.first)) continue;  // đã bấm "Để nguyên"
                String mk = "{\"inline_keyboard\":[[{\"text\":\"⚫ Tắt luôn\",\"callback_data\":\"" + ("f:" + kv.first).substring(0, 64) +
                            "\"},{\"text\":\"Để nguyên\",\"callback_data\":\"" + ("k:" + kv.first).substring(0, 64) + "\"}]]}";
                String name = nameOf(kv.first), room;
                int dot = name.indexOf(" · ");
                if (dot > 0) { room = name.substring(dot + strlen(" · ")); name = name.substring(0, dot); }
                tg::alert(tg::AL_LIGHTS, "lh" + kv.first, "💡 <b>" + esc(name) + " bật hơn " + String(h) + " giờ</b>\n" + (room.length() ? esc(room) + " · " : String("")) + "quên tắt?", mk);
                notify("info", "light", "lh" + kv.first, nameOf(kv.first), "Đã bật hơn " + String(h) + " giờ. Quên tắt?");
            }
        }
        if (WiFi.status() == WL_CONNECTED && !mqtt.connected()) {
            if (!mqttDownSince) mqttDownSince = now;
            else if (now - mqttDownSince > 300000) tg::alert(tg::AL_OFFLINE, "mqtt", "⚠️ <b>Mất máy chủ MQTT hơn 5 phút</b>\nApp không điều khiển được, lịch hẹn vẫn chạy. Bot vẫn dùng được." + whenLine());
        } else {
            mqttDownSince = 0;
        }
    }
    flushLinkBatches();
    if (tg::takeStatusChanged()) publishTgStatus();
}

// =============================================================
// MQTT
// =============================================================
static bool parseOn(const uint8_t *payload, unsigned int len, bool &on) {
    JsonDocument d;
    if (!deserializeJson(d, payload, len) && d.is<JsonObject>()) {
        JsonVariant v = d["on"];
        if (v.is<bool>()) { on = v.as<bool>(); return true; }
        if (v.is<int>()) { on = v.as<int>() != 0; return true; }
        return false;
    }
    String s = toStr(payload, len);
    s.trim();
    s.toLowerCase();
    if (s == "1" || s == "on" || s == "true") { on = true; return true; }
    if (s == "0" || s == "off" || s == "false") { on = false; return true; }
    return false;
}

static void handleAttrsPatch(const String &key, const uint8_t *payload, unsigned int len) {
    JsonDocument patch;
    if (deserializeJson(patch, payload, len) || !patch.is<JsonObject>()) return;
    JsonDocument cur;
    auto it = attrs.find(key);
    if (it != attrs.end()) deserializeJson(cur, it->second);
    for (JsonPair kv : patch.as<JsonObject>()) {
        if (strcmp(kv.key().c_str(), "v")) cur[kv.key()] = kv.value();
    }
    cur["v"] = 1;
    String s;
    serializeJson(cur, s);
    attrs[key] = s;
    publishRaw(String(DEV) + key + "/attrs", s, true);
    sendStairsCfg(key);  // cầu thang: chuyển ngay xuống ESP (ESP báo lại CRC; lệch thì gửi lại)
}

static void reboot() {
    publishStatus(HG_MASTER_ID, false);
    mqtt.disconnect();
    delay(200);
    ESP.restart();
}

static void factoryReset() {
    Serial.println("[!] Xóa toàn bộ cấu hình, khởi động lại...");
    prefs.clear();
    reboot();
}

static void handleNodeCmd(uint8_t id, const uint8_t *payload, unsigned int len) {
    JsonDocument d;
    if (deserializeJson(d, payload, len)) return;
    String cmd = d["cmd"] | "";
    uint8_t code = cmd == "reboot" ? NCMD_REBOOT : cmd == "identify" ? NCMD_IDENTIFY
        : cmd == "factory" ? NCMD_FACTORY : cmd == "resync" ? NCMD_RESYNC : 0;
    if (!code) return;
    if (id == HG_MASTER_ID) {
        if (code == NCMD_REBOOT) reboot();
        else if (code == NCMD_IDENTIFY) led.identify();
        else if (code == NCMD_FACTORY) factoryReset();
        return;
    }
    NodeInfo &n = nodes[id];
    if (!n.hasMac) return publishLog(HG_MASTER_ID, "ESP " + String(id) + " chưa từng vào mạng");
    MsgNodeCmd c = {code, 0};
    for (int i = 0; i < 3; i++) net.send(n.mac, MSG_NODECMD, id, &c, sizeof(c));  // gửi 3 lần cho chắc
}

static void handleSchedules(const uint8_t *payload, unsigned int len) {
    String json = toStr(payload, len);
    if (!schedules.load(json.c_str(), json.length())) {
        publishLog(HG_MASTER_ID, "Lịch hẹn giờ nhận được bị hỏng, giữ lịch cũ");
        return;
    }
    if (loadBlob("sch") != json) prefs.putBytes("sch", json.c_str(), json.length());
    Serial.printf("[sched] %u lịch hẹn\n", (unsigned)schedules.size());
}

static void handleRules(const uint8_t *payload, unsigned int len) {
    String json = toStr(payload, len);
    if (!rules.load(json.c_str(), json.length())) {
        publishLog(HG_MASTER_ID, "Luật tự động nhận được bị hỏng, giữ luật cũ");
        return;
    }
    if (loadBlob("rul") != json) {
        if (json.length() > 12000) publishLog(HG_MASTER_ID, "Luật tự động quá dài để lưu flash (" + String(json.length()) + " byte): vẫn chạy nhưng mất điện sẽ phải chờ máy chủ gửi lại");
        else prefs.putBytes("rul", json.c_str(), json.length());
    }
    Serial.printf("[rule] %u luật\n", (unsigned)rules.size());
}

static void onMqtt(char *topicC, uint8_t *payload, unsigned int len) {
    String topic(topicC);
    if (topic.startsWith(DEV)) {
        int last = topic.lastIndexOf('/');
        String what = topic.substring(last + 1);
        String key = topic.substring(strlen(DEV), last);
        if (what == "set") {
            bool on;
            if (parseOn(payload, len, on)) command(key, on);
        } else if (what == "cfg") {
            handleAttrsPatch(key, payload, len);
        } else if (what == "attrs") {
            attrs[key] = toStr(payload, len);
        }
        return;
    }
    if (topic.startsWith("hg/node/")) {
        int a = 8, b = topic.indexOf('/', a);
        if (b <= a) return;
        String idStr = topic.substring(a, b);
        for (unsigned int i = 0; i < idStr.length(); i++) if (!isDigit(idStr[i])) return;
        int id = idStr.toInt();
        if (id < 0 || id > 250) return;
        String what = topic.substring(b + 1);
        if (what == "config") handleNodeConfig((uint8_t)id, payload, len);
        else if (what == "cmd") handleNodeCmd((uint8_t)id, payload, len);
        else if (what == "ota" && len) handleOtaCmd((uint8_t)id, payload, len);
        else if (what == "tgcmd" && id == HG_MASTER_ID && len) handleTgCmd(payload, len);
        return;
    }
    if (topic == "hg/home/schedules") handleSchedules(payload, len);
    else if (topic == "hg/home/rules") handleRules(payload, len);
}

static void publishMasterHealth() {
    healthAt = millis();
    JsonDocument d;
    d["fw"] = HG_FW_VERSION;
    d["up"] = uptimeSec();
    d["temp"] = chipTemp();
    d["heap"] = ESP.getFreeHeap();
    d["psram"] = ESP.getFreePsram();
    d["rssi"] = WiFi.RSSI();
    d["wifi"] = usingBackup ? "du-phong" : "chinh";
    d["ch"] = WiFi.channel();
    d["reset"] = resetText(resetCode());
    d["sched"] = schedules.size();
    d["enc"] = net.encrypted();
    d["rejected"] = net.rejected();
    publishJson(nodeTopic(HG_MASTER_ID, "health"), d, true);
}

// ----- Chuyển máy chủ MQTT qua cập nhật online (không cần cắm USB) -----
// HiveMQ Serverless bị xóa 31/12/2026 -> sang EMQX Cloud (tài khoản + mật khẩu giữ nguyên).
// Địa chỉ máy chủ không phải bí mật nên ghi thẳng ở đây. Mạch đang nhớ HiveMQ thì thử EMQX trước;
// EMQX không vào được (vd chưa tạo tài khoản) thì quay lại HiveMQ, không bao giờ mất kết nối vì chuyển.
// Vào được EMQX -> nhớ luôn vào flash, lần sau khởi động đi thẳng EMQX.
static const char *const MQTT_RETIRED_HOST = "130d14182c00498e952cad93f9325420.s1.eu.hivemq.cloud";
static const char *const MQTT_NEW_HOST = "ice11186.ala.asia-southeast1.emqxsl.com";
static String mqttAltHost;      // máy chủ dự phòng ("" = không có)
static uint8_t mqttHostFails = 0;

static void mqttSetupHost() {
    if (sec.mqttHost == MQTT_RETIRED_HOST) {
        mqttAltHost = sec.mqttHost;
        sec.mqttHost = MQTT_NEW_HOST;
        Serial.printf("[mqtt] chuyển máy chủ: thử %s (dự phòng: máy chủ cũ)\n", MQTT_NEW_HOST);
    }
    mqtt.setServer(sec.mqttHost.c_str(), sec.mqttPort);
}

/** Không vào được máy chủ này mấy lần liền -> đổi sang máy chủ dự phòng. */
static void mqttMaybeSwitchHost(bool authFail) {
    if (!mqttAltHost.length() || (++mqttHostFails < 3 && !authFail)) return;
    std::swap(sec.mqttHost, mqttAltHost);
    mqttHostFails = 0;
    mqtt.setServer(sec.mqttHost.c_str(), sec.mqttPort);
    mqttRetryAt = millis() + 1000;
    mqttBackoff = 1000;
    Serial.printf("[mqtt] đổi sang máy chủ %s\n", sec.mqttHost.c_str());
}

/** Vào được máy chủ mới: nhớ luôn, bỏ máy chủ cũ. */
static void mqttHostConnected() {
    mqttHostFails = 0;
    if (!mqttAltHost.length() || sec.mqttHost != MQTT_NEW_HOST) return;
    Preferences p;
    p.begin("hgsec", false);
    p.putString("host", sec.mqttHost);
    p.end();
    mqttAltHost = "";
    publishLog(HG_MASTER_ID, "Đã chuyển sang máy chủ MQTT mới (EMQX Cloud)", tg::AL_OTA);
}

static void connectMqtt() {
    String cid = "hg-master-" + WiFi.macAddress();
    cid.replace(":", "");
    const char *will = "{\"v\":1,\"online\":false}";
    Serial.printf("[mqtt] đang nối %s...\n", sec.mqttHost.c_str());
    esp_task_wdt_reset();
    bool ok = mqtt.connect(cid.c_str(), sec.mqttUser.c_str(), sec.mqttPass.c_str(), nodeTopic(HG_MASTER_ID, "status").c_str(), 1, true, will, true);
    esp_task_wdt_reset();
    if (!ok) {
        int st = mqtt.state();
        mqttAuthFail = st == 4 || st == 5;
        char err[120] = {0};
        tls.lastError(err, sizeof(err));
        Serial.printf("[mqtt] lỗi %d%s %s\n", st, mqttAuthFail ? " (SAI tài khoản / mật khẩu MQTT)" : "", err);
        mqttRetryAt = millis() + (mqttAuthFail ? 60000 : mqttBackoff);
        mqttBackoff = std::min<uint32_t>(mqttBackoff * 2, 30000);
        mqttMaybeSwitchHost(mqttAuthFail);
        return;
    }
    Serial.println("[mqtt] đã kết nối");
    mqttBackoff = 1000;
    mqttAuthFail = false;
    publishStatus(HG_MASTER_ID, true);
    const char *subs[] = {"hg/node/+/config", "hg/node/+/cmd", "hg/node/+/ota", "hg/node/0/tgcmd", "hg/dev/+/+/set", "hg/dev/+/+/cfg", "hg/dev/+/+/attrs", "hg/home/schedules", "hg/home/rules"};
    for (const char *s : subs) mqtt.subscribe(s, 1);
    publishMasterHealth();
    publishTgStatus();
    mqttHostConnected();
    // Vừa cập nhật qua mạng và đã lên lại được máy chủ: chốt bản mới là tốt
    if (otaPendingVerify()) {
        otaMarkValid();
        publishOta(HG_MASTER_ID, "done", 100, "Đã lên bản " HG_FW_VERSION);
    }
    for (auto &kv : nodes) if (kv.first != HG_MASTER_ID && kv.second.online) publishStatus(kv.first, true);
    if (bootLogPending) {
        bootLogPending = false;
        if (isBadReset(resetCode())) publishLog(HG_MASTER_ID, String("Vừa khởi động lại do ") + resetText(resetCode()) + resetAdvice(resetCode()));
    }
}

// =============================================================
// WiFi
// =============================================================
// Lý do WiFi từ chối (in ra log bằng lời dễ hiểu, khỏi phải đoán)
static volatile uint8_t wifiReason = 0;
static String wifiSsidFix;  // tên WiFi thật của router nếu secrets.h ghi lệch dấu cách
static uint8_t wifiReasonShown = 0;
static uint32_t wifiScanAt = 0;

static const char *wifiReasonText(uint8_t r) {
    switch (r) {
        case WIFI_REASON_NO_AP_FOUND: return "KHÔNG THẤY WiFi này (sai tên, WiFi chỉ phát 5GHz, hoặc quá xa)";
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT: return "SAI MẬT KHẨU WiFi (hoặc router chặn chuẩn bảo mật)";
        case WIFI_REASON_ASSOC_FAIL: return "router từ chối kết nối (lọc MAC? quá nhiều thiết bị?)";
        case WIFI_REASON_BEACON_TIMEOUT: return "mất sóng WiFi";
        default: return "lý do khác";
    }
}

/** Không thấy WiFi: liệt kê các WiFi 2,4GHz ESP nhìn thấy (để so tên cho đúng). */
static void wifiScanReport() {
    if (wifiScanAt && millis() - wifiScanAt < 120000) return;
    wifiScanAt = millis();
    WiFi.disconnect();  // đang thử kết nối thì không quét được
    delay(100);
    esp_task_wdt_reset();
    int n = WiFi.scanNetworks(false, true);
    esp_task_wdt_reset();
    Serial.printf("[wifi] ESP nhìn thấy %d WiFi (chỉ bắt được 2,4GHz):\n", n);
    String want = usingBackup ? sec.wifiSsid2 : sec.wifiSsid;
    String wantTrim = want;
    wantTrim.trim();
    for (int i = 0; i < n && i < 15; i++) {
        String s = WiFi.SSID(i);
        String sTrim = s;
        sTrim.trim();
        bool exact = s == want;
        bool near = !exact && sTrim.length() && sTrim == wantTrim;
        Serial.printf("   \"%s\"  sóng %d dBm  kênh %d%s\n", s.c_str(), WiFi.RSSI(i), WiFi.channel(i),
            exact ? "   <- đúng tên trong secrets.h" : near ? "   <- GẦN ĐÚNG (khác dấu cách): tự dùng tên này" : "");
        // Tên chỉ khác dấu cách đầu/cuối (lỗi rất hay gặp): tự dùng tên thật của router
        if (near) wifiSsidFix = s;
    }
    WiFi.scanDelete();
}

static void wifiBegin(bool backup) {
    if (backup != usingBackup) wifiSsidFix = "";
    usingBackup = backup;
    WiFi.disconnect();
    String ssid = wifiSsidFix.length() ? wifiSsidFix : (backup ? sec.wifiSsid2 : sec.wifiSsid);
    WiFi.begin(ssid.c_str(), (backup ? sec.wifiPass2 : sec.wifiPass).c_str());
    wifiLastOk = millis();
    Serial.printf("[wifi] đang nối \"%s\"\n", ssid.c_str());
}

static void wifiLoop() {
    bool up = WiFi.status() == WL_CONNECTED;
    if (up) {
        if (!wifiWasConnected) {
            wifiConnectedAt = millis();
            Serial.printf("[wifi] đã nối, IP %s, kênh %d, sóng %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.channel(), WiFi.RSSI());
        }
        wifiWasConnected = true;
        wifiLastOk = millis();
        return;
    }
    wifiWasConnected = false;
    if (wifiReason && wifiReason != wifiReasonShown) {
        wifiReasonShown = wifiReason;
        Serial.printf("[wifi] không vào được: %s (mã %u)\n", wifiReasonText(wifiReason), wifiReason);
        if (wifiReason == WIFI_REASON_NO_AP_FOUND) {
            wifiScanReport();
            wifiBegin(usingBackup);
        }
    }
    // Mất WiFi 30 giây: thử lại (đổi sang WiFi dự phòng nếu có)
    if (millis() - wifiLastOk > 30000) {
        wifiReasonShown = 0;
        wifiBegin(sec.wifiSsid2.length() ? !usingBackup : false);
    }
}

static void ledLoop() {
    if (!linkOk) { led.color(40, 0, 0); led.set(LED_ERROR); }
    else if (WiFi.status() != WL_CONNECTED) { led.color(0, 0, 40); led.set(LED_SEARCH); }
    else if (mqttAuthFail) { led.color(40, 0, 0); led.set(LED_ERROR); }
    else if (!mqtt.connected()) { led.color(40, 25, 0); led.set(LED_SEARCH); }
    else { led.color(0, 30, 0); led.set(LED_OK); }
    led.loop();
}

static void serialLoop() {
    if (!Serial.available()) return;
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line == "info") {
        Serial.printf("HomeGlass trung tâm %s | WiFi %s (%d dBm, kênh %d) | MQTT %s | %u ESP | %u lịch | %.1f°C | khởi động do %s\n",
            HG_FW_VERSION, WiFi.status() == WL_CONNECTED ? "OK" : "chưa", WiFi.RSSI(), WiFi.channel(),
            mqtt.connected() ? "OK" : "chưa", (unsigned)nodes.size(), (unsigned)schedules.size(), chipTemp(), resetText(resetCode()));
        for (auto &kv : nodes) {
            if (kv.first == HG_MASTER_ID) continue;  // chính nó
            Serial.printf("  ESP %u: %s, %u thiết bị%s\n", kv.first, kv.second.online ? "online" : "offline",
                kv.second.table.n, kv.second.hasHb ? (", " + String(kv.second.hb.temp10 / 10.0f, 1) + "°C").c_str() : "");
        }
        Serial.printf("  ESP-NOW gửi OK %u, lỗi %u | gói bị từ chối %u | mã hóa %s\n",
            (unsigned)net.sentOk(), (unsigned)net.sentFail(), (unsigned)net.rejected(), net.encrypted() ? "có" : "không");
        localSensors.printInfo();
        for (auto &kv : senVals) {
            Serial.printf("  cảm biến %s:", kv.first.c_str());
            for (uint8_t k = 0; k < kv.second.n; k++) Serial.printf(" %.2f", kv.second.v[k]);
            Serial.printf(" (%lu giây trước)\n", (unsigned long)((millis() - kv.second.at) / 1000));
        }
        Serial.println("  " + rules.status());
    } else if (line == "reboot") {
        reboot();
    } else if (line == "factory") {
        factoryReset();
    } else if (line.length()) {
        Serial.println("Lệnh: info | reboot | factory");
    }
}

// =============================================================
void setup() {
    Serial.begin(115200);
    delay(300);
    Serial.printf("\n=== HomeGlass ESP trung tâm %s (khởi động do %s) ===\n", HG_FW_VERSION, resetText(resetCode()));

    led.begin();
    button.begin();
    prefs.begin("hgm", false);

    outputs.begin();
    outputs.onDone(onLocalDone);
    localSensors.begin(onLocalSensor, [](const String &text) { publishLog(HG_MASTER_ID, text); });
    rules.setClock(&schedules);  // dùng chung toạ độ nhà + múi giờ với lịch hẹn
    rules.setEnv({[](const String &key, bool on) { command(key, on); }, ruleState, ruleSensor, ruleNotify});
    loadAll();

    bool hasSecrets = loadSecrets(sec);
    if (!sec.wifiSsid.length() || !sec.mqttHost.length()) {
        Serial.println("[!] Chưa có WiFi / MQTT trong flash: nạp qua USB 1 lần bằng bản có secrets.h (docs/nap-code.md)");
    }
    Serial.printf("[boot] khóa từ %s\n", secretsBuiltIn() ? "secrets.h (bản nạp USB)" : "flash (bản cập nhật qua mạng)");

    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);          // không ngủ: ESP-NOW nhận lệnh tức thì
    WiFi.setAutoReconnect(true);
    WiFi.setHostname("homeglass-trung-tam");
    WiFi.onEvent([](WiFiEvent_t event, WiFiEventInfo_t info) {
        if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) wifiReason = info.wifi_sta_disconnected.reason;
        if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) wifiReason = 0;
    });
    wifiBegin(false);

    linkOk = hasSecrets && net.begin(sec.netKey.c_str(), HG_MASTER_ID);
    if (!linkOk) Serial.println("[!] Khóa mạng HG_NET_KEY sai / chưa có (cần đúng 64 ký tự hex, khác toàn số 0)");
    for (auto &kv : nodes) if (kv.second.hasMac && kv.first != HG_MASTER_ID) net.addPeer(kv.second.mac);

    tg::begin();  // bot Telegram (luồng riêng, tự chờ có WiFi)

    configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");  // giờ chuẩn UTC

    tls.setCACert(HG_ROOT_CA);
    tls.setHandshakeTimeout(20);
    mqttSetupHost();
    mqtt.setBufferSize(16384);
    mqtt.setKeepAlive(30);
    mqtt.setSocketTimeout(10);
    mqtt.setCallback(onMqtt);

#if ESP_ARDUINO_VERSION_MAJOR >= 3
    esp_task_wdt_config_t wdt = {WDT_TIMEOUT_S * 1000, 0, true};
    esp_task_wdt_reconfigure(&wdt);
#else
    esp_task_wdt_init(WDT_TIMEOUT_S, true);
#endif
    esp_task_wdt_add(NULL);
}

void loop() {
    esp_task_wdt_reset();
    uint32_t now = millis();

    wifiLoop();
    if (WiFi.status() == WL_CONNECTED) {
        if (mqtt.connected()) {
            mqtt.loop();
        } else if ((int32_t)(now - mqttRetryAt) >= 0) {
            // TLS cần giờ chuẩn để kiểm tra chứng chỉ: chờ tối đa 20 giây
            if (net.now() || (int32_t)(now - wifiConnectedAt) > 20000) connectMqtt();
        }
    }

    Packet p;
    while (net.poll(p)) handlePacket(p);

    beaconIfDue();
    otaLoop();
    telegramLoop();

    // Bản vừa cập nhật mà 10 phút chưa lên được máy chủ -> coi như hỏng, quay về bản cũ
    if (otaPendingVerify() && uptimeSec() > 600) {
        Serial.println("[ota] bản mới không kết nối được máy chủ sau 10 phút -> quay về bản cũ");
        otaRollback();
    }

    pendingLoop();
    outputs.loop();
    localSensors.loop(now);
    if (now - rulesAt >= 100) { rulesAt = now; rules.loop(net.now()); }
    if (now - nodesAt >= 1000) { nodesAt = now; nodesLoop(); sensorsLoop(); }
    if (now - tempAt >= TEMP_EVERY_MS) { tempAt = now; publishTemp(HG_MASTER_ID, chipTemp()); }
    if (now - healthAt >= HG_HEALTH_MS) publishMasterHealth();
    if (now - schedAt >= 5000) {
        schedAt = now;
        schedules.loop(net.now(), [](const String &key, bool on) { command(key, on); });
    }
    if (statesSaveAt && (int32_t)(now - statesSaveAt) >= 0) {
        statesSaveAt = 0;
        if (outputs.states() != savedLocalStates) {
            savedLocalStates = outputs.states();
            prefs.putUShort("s0", savedLocalStates);
        }
    }

    switch (button.loop()) {
        case BTN_SHORT: led.identify(); break;
        case BTN_LONG: factoryReset(); break;
        default: break;
    }
    ledLoop();
    serialLoop();
    chipTemp();
    delay(1);  // nhường CPU cho WiFi
}
