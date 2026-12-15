# AGENTS.md — hướng dẫn cho AI làm việc với HomeGlass

File này dành cho AI (Claude, Codex, Copilot…) chưa từng thấy dự án, để hiểu đủ và tự sửa lỗi.
Nếu README.md hoặc tài liệu khác nói khác file này, **file này đúng hơn**. README còn nhắc HiveMQ và
lộ trình cũ, đường dẫn `firmware/master/` trong đó thực ra là `firmware/src/master/`.

Người dùng nói **tiếng Việt**, là học sinh, muốn trả lời ngắn và dễ hiểu. Đây là **hệ thống thật đang
chạy trong nhà** (nhà 2 tầng), không phải bài tập: thận trọng với mọi thứ chạm tới ESP thật.

---

## 1. Dự án là gì

Nhà thông minh tự làm: app (web PWA) bật/tắt đèn, quạt, ổ cắm, servo gạt công tắc tường, đèn cầu thang,
cảm biến + luật tự động, bot Telegram.

```
App web (PWA) / app Android (WebView) / app Windows (WebView2)
        │  MQTT qua WSS 8084, path /mqtt
        ▼
EMQX Cloud Serverless (bản miễn phí)          ← đã bỏ HiveMQ từ 2026-11-28
        │  MQTT TLS 8883
        ▼
ESP32-S3 N16R8 "master" (trung tâm, WiFi nhà, Telegram, lịch hẹn, luật)
        │  ESP-NOW (có chữ ký + mã hóa)
        ▼
ESP32-C3 super mini "node" (mỗi phòng 1 con, 1 firmware chung, chỉ khác số id)
```

- Repo công khai: https://github.com/ThaiDat-deptrai/HomeGlass, nhánh `main`.
- Web chạy trên GitHub Pages: https://thaidat-deptrai.github.io/HomeGlass/app/ (trang gốc tự chuyển
  sang `app/`). Pages build lại khoảng 1 phút sau khi push lên `main`.
- Repo `SmartHome_Project` bên cạnh chỉ là bản demo cũ (tầng 2), **không** phát triển ở đó.

## 2. Bản đồ thư mục

| Đường dẫn | Nội dung |
|---|---|
| `app/` | App web vanilla JS (không framework, không bước build). Chi tiết từng file: `docs/kien-truc.md` |
| `app/index.html` | Chứa `HG_VERSION` và danh sách `JS_FILES` (import map chống cache) |
| `app/js/core/` | Lõi: `store`, `protocol` (giao thức MQTT + `CHANNEL_PINS`), `sync`, `auth`, `sensors`, `auto`, `schedules`, `firmware` (OTA), `errlog`… |
| `app/js/transport/` | `mqtt.js` (nhà thật) và `demo.js` (nhà ảo). UI và lõi dùng chung cho cả hai |
| `app/js/ui/` | Router, các màn hình trong `views/`, sheet, toast, `dom.js` (hàm `html` chống XSS) |
| `config/home.json` | Cấu hình nhà mặc định (tầng → phòng → thiết bị). Cấu hình thật của người dùng nằm trên máy / MQTT |
| `firmware/` | PlatformIO. `src/master/` (S3), `src/node/` (C3), `lib/hgcore/` (dùng chung: link ESP-NOW, outputs, sensors, secrets, sys) |
| `firmware/include/hg_config.h` | `HG_FW_VERSION`, bảng chân `HG_CH_PINS` cho từng chip |
| `firmware/include/secrets.example.h` | Mẫu. `secrets.h` thật **chỉ ở máy người dùng**, bị gitignore |
| `firmware/bin/` | Bin OTA công khai + `manifest.json` (master tải từ GitHub Pages) |
| `android/` | App Android `vn.homeglass`: WebView mở web trên Pages. Không dùng AndroidX |
| `desktop/` | App Windows bằng Rust (tao + wry/WebView2): khay hệ thống, thông báo, tự cập nhật. `desktop/bin/` + `latest.json` |
| `tools/` | Script phát hành, nạp ESP mới, sao lưu, ESP giả lập |
| `tests/` | Test chạy trong trình duyệt: `mqtt.html` (broker giả), `commands.html` (trợ lý tiếng Việt) |
| `docs/` | Tài liệu chi tiết (mục 8) |

## 3. Phiên bản: đặt ở đâu

| Phần | Chỗ sửa | Hiện tại |
|---|---|---|
| Web | `var HG_VERSION` trong `app/index.html` | 0.16.1 |
| Firmware | `HG_FW_VERSION` trong `firmware/include/hg_config.h` | 0.5.0 |
| Windows | `version` trong `desktop/Cargo.toml` | 1.0.1 |
| Android | `versionCode` / `versionName` trong `android/app/build.gradle` | 3 / 1.2 |

Bản ổn định được gắn git tag (`v0.x.y`).

## 4. Lệnh build / chạy / test / phát hành

**Web (chạy thử trên máy):** ở thư mục gốc repo chạy `py -m http.server 5501`, rồi mở
`http://localhost:5501/app/`. Mở thẳng file sẽ không đọc được cấu hình. Test lõi ở
`http://localhost:5501/tests/mqtt.html` và `tests/commands.html`. Có thể dùng ESP giả lập
`tools/esp-gia-lap.html` để thử với broker thật khi chưa có mạch.

**Phát hành web:** sửa code, **tăng `HG_VERSION`**, commit rồi push. App đang mở sẽ tự tải lại khi thấy
`HG_VERSION` mới (lúc mở lại app hoặc sau hơn 10 phút không dùng).

**Firmware:**
- PlatformIO **không có trong PATH**: dùng `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`.
  Platform `espressif32@6.9.0` (Arduino 2.0.17), rollback bật trong sdkconfig.
- Env: `master` / `node` = bản nạp USB (**có** `secrets.h`); `master_ota` / `node_ota` = bản công khai
  (`-DHG_PUBLIC_BUILD`, **không** có bí mật).
- Build thử: `pio run -d firmware -e node` (hoặc `-e master`).
- Nạp ESP mới qua USB: `powershell -ExecutionPolicy Bypass -File tools\nap-esp-moi.ps1 <số>`
  (`0` = trung tâm). Script tự tìm cổng COM, nhận chip, nạp, đặt `id`, chờ báo "đã nối trung tâm".
  Hướng dẫn đầy đủ: `docs/nap-code.md`.
- Phát hành OTA: tăng `HG_FW_VERSION` → chạy `tools/phat-hanh-firmware.ps1` → commit + push. Script build
  bản công khai vào `firmware/bin/` + `manifest.json`, và **từ chối** nếu tìm thấy chuỗi bí mật trong bin.
  App sẽ hiện "Có bản mới" ở Cài đặt → Phòng & thiết bị → ESP. Master tải bin, kiểm SHA-256 + chip id,
  rồi chuyển tiếp cho node qua ESP-NOW (gói 20-24). Bản mới phải tự xác nhận (master: nối MQTT trong
  10 phút; node: có beacon trong 5 phút), nếu không thì tự quay về bản cũ.

**Android:** `cd android`, đặt `$env:JAVA_HOME` = JDK 17
(`C:\Program Files\Microsoft\jdk-17.0.21.102-hotspot`), rồi chạy `.\gradlew.bat assembleRelease --offline`.
Gradle 8.14.3, AGP 8.13.0, SDK 36, minSdk 29. Khóa ký app nằm **ngoài git**
(`D:\Test Html cho Smart Home\HomeGlass-SaoLuu\khoa-app\`). Mất khóa thì người dùng phải gỡ app cài lại.

**Windows:** tăng `version` trong `desktop/Cargo.toml` → chạy `tools/phat-hanh-desktop.ps1` → commit + push.
Thay đổi chỉ ở web thì không cần phát hành lại app Windows. Gỡ lỗi: `HomeGlass.exe --devtools`
(CDP 9229), `--portable`, `--url=http://localhost:5501/app/`. Log ở `%LOCALAPPDATA%\HomeGlass\log.txt`.

**Sao lưu tự động:** hook `.git/hooks/post-commit` chạy `tools/sao-luu.ps1`, chép code + lịch sử git
sang `D:\Test Html cho Smart Home\HomeGlass-SaoLuu\`. Clone mới thì cài lại bằng
`tools\sao-luu.ps1 -Install`.

## 5. Quy tắc cứng (không được phá)

1. **Không bao giờ** commit, in ra, hay dán vào chat/log nội dung `firmware/include/secrets.h`, mật khẩu
   WiFi/MQTT, token Telegram, khóa ký Android. Trên ESP, bí mật nằm trong NVS (`hgsec`, Telegram ở
   `hgtg`), không bao giờ gửi qua MQTT. Trước khi push, rà diff tìm mật khẩu.
2. Bin OTA công khai không được chứa bí mật. Không nạp bin công khai cho ESP mới tinh (nó không có
   WiFi/MQTT): ESP mới phải nạp USB một lần bằng env `master`/`node`.
3. **Mỗi thay đổi code web phải tăng `HG_VERSION`.** File JS mới phải thêm vào `JS_FILES` trong
   `app/index.html`. Nếu quên, trình duyệt trộn module cũ và mới, app treo ở "Đang mở nhà…".
4. Bảng kênh → GPIO nằm ở **2 chỗ** phải sửa cùng lúc: `HG_CH_PINS` trong `firmware/include/hg_config.h`
   và `CHANNEL_PINS` trong `app/js/core/protocol.js`.
5. Giới hạn EMQX miễn phí: tối đa 10 tin/giây mỗi client (app và master tự giới hạn 8/giây), tối đa
   10 bộ lọc subscribe mỗi client (app dùng 5, master dùng 8), tin tối đa 1 MB. Đừng thêm subscribe
   bừa bãi.
6. Tin Telegram dùng `parse_mode` HTML: **luôn** bọc chữ do người dùng đặt bằng `esc()`
   (trong `firmware/src/master/main.cpp`). Gặp lỗi 400 về
   định dạng thì gửi lại dạng chữ thường.
7. Đổi giao thức phải tương thích ngược (thêm, không sửa nghĩa cũ). Xem `docs/giao-thuc.md` mục 7.
   Gói ESP-NOW mới được thêm vào, không đổi số phiên bản link.
8. Chữ hiển thị trong HTML phải đi qua hàm `html` trong `ui/dom.js` (chống XSS).
9. Tính năng **mới** chỉ code khi người dùng nói "chốt". Sửa lỗi thì làm được ngay.
10. Không nạp ESP thật, không OTA, không cài app lên máy/điện thoại khi người dùng chưa đồng ý.
11. Git dùng email noreply của GitHub (đặt riêng trong repo). Không đổi sang email thật của người dùng.
12. Thiết kế theo `docs/do-ben.md`: hỏng thì sửa bằng "nạp lại / khôi phục file / đọc nhật ký lỗi", không
    phải viết lại code (watchdog, kết nối lại có backoff, cấu hình trong flash có checksum, rollback OTA,
    nhịp sức khỏe, kênh nhật ký lỗi).

## 6. Phần cứng (để hiểu lỗi)

- 5 ESP đang chạy: 1 S3 trung tâm + 4 C3 (id 1-4). Số cổng COM đổi mỗi lần cắm.
- Mở cổng USB-CDC của C3 sẽ reset chip: đọc log **ít nhất 40 giây** mới thấy "đã nối trung tâm".
- Servo gạt công tắc tường: BẬT = 0° hoặc 180° (tùy công tắc), TẮT = phía ngược lại, **nghỉ ở 90°** để
  người vẫn gạt tay được. Công tắc tường luôn phải dùng được kể cả khi mất mạng.
- C3 super mini nóng nhanh: firmware có chống nóng (xem `docs/nap-code.md` mục 7).
- Cầu thang: 2 cầu thang × 13 bậc, LED 12 V, mỗi cầu thang 1 C3 + MCP23017 hoặc PCA9685, cảm biến
  VL53L0X. Phần này **chưa thử trên mạch** và người dùng đã dừng phát triển: để nguyên.

## 7. Bẫy và lỗi từng gặp

- App treo "Đang mở nhà…": quên tăng `HG_VERSION` hoặc quên thêm file vào `JS_FILES`.
- Ứng dụng Android giật: hiệu ứng `backdrop-filter`. Web tự thêm class `html.hg-lite` khi user agent có
  `HomeGlassApp/` để tắt kính mờ. Đừng bỏ.
- Trợ lý giọng nói (Web Speech API) thường không chạy trong WebView Android.
- Master nhớ host HiveMQ cũ sẽ tự chuyển sang EMQX. App cũng tự đổi URL HiveMQ đã lưu sang EMQX.
- Ô "Sessions" trên trang EMQX cập nhật chậm vài phút: đừng kết luận ESP rớt mạng chỉ vì nó.
- Chứng chỉ: `firmware/src/master/ca_cert.h` (ISRG X1 + DigiCert G2 cho EMQX), `ca_telegram.h` (chuỗi
  GoDaddy của api.telegram.org). TLS lỗi sau khi bên kia đổi CA thì cập nhật các file này.
- Thanh tab: lăn chuột phải cuộn mượt liên tục, người dùng **không** muốn dừng từng mục.

## 8. Tài liệu sâu hơn (`docs/`)

| File | Nội dung |
|---|---|
| `kien-truc.md` | 3 lớp của app (ui → core → transport), từng file làm gì, interface transport |
| `giao-thuc.md` | Kênh MQTT `hg/...`, bảng kênh, LWT, đồng bộ, ESP-NOW, quy tắc đổi giao thức |
| `tu-dong.md` | Cảm biến (10 driver) và luật tự động chạy trên ESP |
| `nap-code.md` | Cài công cụ, `secrets.h`, nạp từng loại ESP, đấu dây, OTA, xử lý sự cố |
| `do-ben.md` | Nguyên tắc độ bền và quy trình khi có sự cố |
| `telegram.md` | Bot Telegram: cài đặt, lệnh, cảnh báo |
| `thong-bao-dao.md` | Kênh `hg/notify` cho app Dynamic Island (IslandDrop / Atoll) |
| `cai-app.md` | Cài PWA ra màn hình chính, service worker |
| `cong-tac-servo.md`, `cau-thang.md` | Phần cứng servo và cầu thang |
| `sao-luu.md` | Sao lưu và khôi phục |
| `desktop/README.md` | App Windows |

**Giữ file này luôn đúng:** đổi kiến trúc, lệnh, quy tắc hay phiên bản thì sửa AGENTS.md trong cùng commit.
