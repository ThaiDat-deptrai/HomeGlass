// =============================================================
// RULES - luật tự động "Khi ... Nếu ... Thì ..." chạy NGAY TRÊN ESP trung tâm
// -------------------------------------------------------------
// App soạn luật (Cài đặt -> Cảm biến & tự động), dịch ra JSON gọn gửi lên kênh
// hg/home/rules (giữ lại). ESP trung tâm lưu flash -> mất Internet / tắt app vẫn chạy.
// Định dạng: docs/tu-dong.md.
//
//   KHI (1 trong các điều sau xảy ra):
//     - cảm biến thỏa điều kiện (>, <, =...) - có độ trễ (h) chống bật tắt liên tục,
//       và "giữ đủ" (for) N giây (vd: "không có người đủ 5 phút")
//     - nút / cảm biến chạm: bấm, bấm đúp, giữ
//     - thiết bị vừa bật / vừa tắt
//     - đến giờ (giờ cố định / mặt trời lặn / mọc ± phút)
//   NẾU (tất cả phải đúng): khung giờ, ngày trong tuần, giá trị cảm biến, thiết bị đang bật/tắt
//   THÌ (lần lượt): bật / tắt / đảo thiết bị, chờ N giây, gửi thông báo
//     - "max": tự tắt sau N giây (an toàn cho máy bơm, sưởi...)
//   Chế độ: chạy lại từ đầu khi lại thỏa (đèn theo người) hoặc bỏ qua khi đang chạy.
//   Nghỉ (cool): đã chạy thì chờ N giây mới cho chạy lại.
// =============================================================
#pragma once
#include <Arduino.h>
#include <vector>

#include "schedules.h"

struct RuleEnv {
    void (*cmd)(const String &key, bool on);
    int (*state)(const String &key);   // 1 bật, 0 tắt, -1 chưa biết
    bool (*sensor)(const String &key, uint8_t i, float &v);
    void (*notify)(const String &level, const String &title, const String &text, const String &rule);
};

class Rules {
public:
    /** JSON từ app. Sai -> giữ luật cũ, trả về false. */
    bool load(const char *json, size_t len);
    void setEnv(const RuleEnv &env) { env_ = env; }
    void setClock(const Schedules *s) { clock_ = s; }

    void onSensor(const String &key, uint8_t count, const float v[3]);
    void onEvent(const String &key, uint8_t ev);
    void onDevice(const String &key, bool on);
    /** Gọi mỗi ~200 ms. epoch = giờ chuẩn (0 = chưa có giờ). */
    void loop(uint32_t epoch);

    size_t size() const { return rules_.size(); }
    String status() const;   // vd cho Serial "info"

private:
    enum TrKind : uint8_t { TR_SENSOR, TR_EVENT, TR_DEVICE, TR_TIME };
    enum Op : uint8_t { OP_GT, OP_LT, OP_GE, OP_LE, OP_EQ, OP_NE };
    struct Trigger {
        uint8_t kind = TR_SENSOR;
        String key;
        uint8_t idx = 0;     // giá trị thứ mấy của cảm biến (nhiệt = 0, ẩm = 1...)
        uint8_t op = OP_GT;
        float val = 0, hys = 0;
        uint32_t forMs = 0;
        uint8_t ev = 0;      // TR_EVENT: 0 = bất kỳ, 1 bấm, 2 bấm đúp, 3 giữ
        int8_t on = -1;      // TR_DEVICE: 1 vừa bật, 0 vừa tắt, -1 cả hai
        SchedTime at;        // TR_TIME
        // trạng thái
        bool known = false, truth = false, fired = true;
        uint32_t since = 0, mark = 0;
    };
    struct Cond {
        uint8_t kind = 0;    // 0 cảm biến, 1 thiết bị, 2 khung giờ
        String key;
        uint8_t idx = 0, op = OP_GT;
        float val = 0;
        int8_t on = 1;
        SchedTime a, b;
    };
    struct Action {
        uint8_t kind = 0;    // 0 thiết bị, 1 chờ, 2 thông báo
        String key;
        int8_t on = 1;       // 1 bật, 0 tắt, 2 đảo
        uint32_t ms = 0;     // chờ (kind 1) / tự tắt sau (kind 0, "max")
        String level, title, text;
    };
    struct Rule {
        String id, name;
        bool enabled = true;
        uint8_t days = 0x7F;
        bool restart = true;
        uint32_t coolMs = 0;
        std::vector<Trigger> tr;
        std::vector<Cond> cd;
        std::vector<Action> act;
        // đang chạy
        bool running = false;
        size_t step = 0;
        uint32_t waitUntil = 0, lastRun = 0;
        bool everRun = false;
    };
    struct AutoOff { String key; uint32_t at; };

    static bool compare(uint8_t op, float v, float t);
    bool truthWithHys(const Trigger &t, float v) const;
    bool conditionsOk(const Rule &r, uint32_t epoch) const;
    void fire(Rule &r, uint32_t now);
    void runSteps(Rule &r, uint32_t now);
    void localTime(uint32_t epoch, int &minute, int &wday, int &yday) const;

    std::vector<Rule> rules_;
    std::vector<AutoOff> autoOff_;
    RuleEnv env_ = {};
    const Schedules *clock_ = nullptr;
    uint32_t epoch_ = 0, tickAt_ = 0;
};
