# Cảm biến & luật tự động

Khai báo cảm biến và tạo luật "**Khi … Nếu … Thì …**" ngay trong app (**Cài đặt → Cảm biến & tự động**). Không cần sửa code.

- ESP đọc cảm biến theo danh sách app gửi xuống (driver chung trong `firmware/lib/hgcore/hg_sensors.cpp`).
- Luật chạy **trên ESP trung tâm** (`firmware/src/master/rules.cpp`): tắt app, mất Internet vẫn chạy. Chỉ cần ESP trung tâm và ESP phòng còn điện.
- Cần firmware **0.5.0** trở lên cho cả trung tâm và ESP có cắm cảm biến. Cập nhật qua mạng như mọi bản khác.

## Loại cảm biến

| Nhóm | Loại | Đấu dây |
|---|---|---|
| Phát hiện người | PIR HC-SR501, radar RCWL-0516 / LD2410 | OUT → GPIO, VCC 5V, GND |
| | VL53L0X (khoảng cách laser) | I2C (C3: SDA 20 / SCL 21 · S3: 8 / 9). Nhiều con trên 1 ESP: con nào cũng nối XSHUT |
| | HC-SR04 (siêu âm) | TRIG → GPIO, ECHO → GPIO **qua cầu chia áp** (ECHO ra 5V) |
| Nút & công tắc | TTP223 (chạm) | I/O → GPIO. Báo bấm / bấm đúp / giữ |
| | Nút nhấn, công tắc gạt | 1 chân → GPIO, 1 chân → GND (không cần điện trở) |
| | Công tắc từ cửa (reed) | 1 dây → GPIO, 1 dây → GND |
| Nước & đất | Phao, mưa (D0), rò nước (D0) | Chân D0 / công tắc → GPIO |
| | Độ ẩm đất, mực nước, mưa (A0) | A0 → chân **analog** (C3: GPIO 0, 1, 3, 4) |
| Nhiệt độ & không khí | DHT11 / DHT22 | DATA → GPIO (module có sẵn điện trở kéo lên) |
| | SHT30/31, AHT10/20, BME280/BMP280 | I2C |
| | DS18B20 | DATA → GPIO + **điện trở 4,7kΩ** lên 3,3V |
| | Khí gas MQ-2 / MQ-135 (A0) | A0 → chân analog qua cầu chia áp. Cần làm nóng 1–2 phút |
| Ánh sáng | Quang trở LDR (A0) | A0 → chân analog |
| | BH1750 | I2C |
| Khác | Chân vào bật/tắt, chân analog bất kỳ | Tùy |

Giới hạn:
- Mỗi ESP tối đa **8 cảm biến**.
- App không cho chọn chân đang dùng cho đèn, servo hay chân XSHUT cầu thang. App cũng không cho chọn chân khởi động.
- Cảm biến analog cần **hiệu chỉnh**: số đo thô (0–4095) ứng với 0% và 100%. Muốn xem số thô thì đặt 2 ô bằng nhau, lưu lại rồi đọc số trên app.
- Cảm biến hỏng hay rút dây: app hiện "–", nhật ký lỗi ghi 1 dòng, ESP tự thử lại mỗi 15 giây, không treo.

## Luật

| Phần | Có gì |
|---|---|
| **KHI** (1 trong các điều) | Cảm biến thỏa điều kiện (>, <, =…), có "**giữ đủ** N giây/phút" và "độ trễ" chống bật tắt liên tục · Nút / chạm: bấm, bấm đúp, giữ · Thiết bị vừa bật / tắt · Đến giờ, mặt trời lặn / mọc ± phút |
| **NẾU** (tất cả đúng) | Khung giờ (qua nửa đêm được) · Giá trị cảm biến · Thiết bị đang bật / tắt · Ngày trong tuần |
| **THÌ** (lần lượt) | Bật / tắt / đảo thiết bị (kèm **tự tắt sau N giây** để an toàn) · Chạy kịch bản · Chờ · Thông báo (điện thoại, máy tính, Telegram) |
| Tùy chọn | Đang chạy dở mà lại thỏa: chạy lại từ đầu hoặc bỏ qua · Nghỉ giữa 2 lần chạy |

Mẫu dựng sẵn: chọn mẫu, chọn cảm biến và thiết bị là xong.

| Mẫu | Làm gì |
|---|---|
| Có người bật đèn | Tạo 2 luật: thấy người thì bật, không còn ai đủ 3 phút thì tắt. PIR giữ mức cao suốt lúc người cử động, nên "tắt sau 3 phút kể từ lúc thấy" sẽ tắt đèn khi người vẫn trong phòng. |
| Chạm thì đảo đèn | Biến nút hoặc cảm biến chạm thành công tắc |
| Tưới cây | Đất khô hơn 30% đủ 30 giây thì bơm 60 giây. Bơm tự ngắt sau 90 giây kể cả khi lỗi, và nghỉ 30 phút giữa 2 lần tưới. |
| Báo cửa mở ban đêm | Cửa mở trong 23:00–5:30 thì báo động |
| Nóng bật quạt | Tạo 2 luật: trên 32°C thì bật, dưới 29°C thì tắt |
| Trời tối bật đèn | Ánh sáng dưới ngưỡng thì bật đèn |
| Báo động gas / rò nước | Cảm biến vượt ngưỡng thì báo động |
| Tự tạo từ đầu | Tự ghép Khi / Nếu / Thì |

Các lớp an toàn của bộ chạy luật:
- Một luật không chạy 2 lần trong 250 ms, để luật không tự gọi nhau liên tục.
- Mỗi luật gửi tối đa 1 thông báo trong 30 giây.
- Hẹn "tự tắt" luôn chạy, kể cả khi luật bị sửa giữa chừng.
- Giá trị cảm biến cũ hơn 15 phút coi như không biết, nên điều kiện "NẾU" trên cảm biến đó sẽ không đúng.

"Chạy thử" trong app làm ngay các bước **THÌ** (bỏ qua KHI / NẾU), để kiểm tra dây và thiết bị.

## Kênh MQTT

| Kênh | Ai gửi | Nội dung |
|---|---|---|
| `hg/home/auto` (giữ lại) | app | `{rev, sensors, rules, run}`: bản đầy đủ để các app sửa |
| `hg/home/rules` (giữ lại) | app | `{rev, list}`: luật đã dịch gọn, ESP trung tâm đọc và lưu flash |
| `hg/node/<số>/config` (giữ lại) | app | Bảng kênh, thêm mục `sensors: [{k, n, t, p, p2, f, ad, m, a, b, pe}]` |
| `hg/sen/<mã>/v` (giữ lại) | trung tâm | `{"v":[...], "ok":1}`, hoặc `{"ok":0}` khi không đọc được. Tối đa 1 tin/giây/cảm biến |
| `hg/sen/<mã>/ev` | trung tâm | `{"ev":1|2|3}`: bấm / bấm đúp / giữ |

Ý nghĩa các trường cảm biến:

| Trường | Nghĩa |
|---|---|
| `t` | driver: `digital` `analog` `vl53l0x` `ultrasonic` `dht` `bh1750` `sht3x` `aht` `bme280` `ds18b20` |
| `p`, `p2` | chân GPIO |
| `f` | cờ: 1 đảo, 2 kéo lên, 4 kéo xuống, 8 kiểu nút |
| `a`, `b` | digital: chống dội (ms). analog: hiệu chỉnh 0% / 100% |
| `m` | 11 / 22 (DHT) |
| `ad` | địa chỉ I2C |
| `pe` | chu kỳ đọc (ms) |

Luật đã dịch:

```json
{"id":"r1","n":"Tưới cây","en":1,"days":127,"re":0,"cool":1800,
 "tr":[{"t":"s","k":"dat-vuon","i":0,"op":"<","v":30,"h":5,"for":30}],
 "cd":[{"t":"w","a":{"kind":"time","time":"05:00","offset":0},"b":{"kind":"sunset","time":"00:00","offset":-30}}],
 "do":[{"t":"d","k":"t1-vuon/bom","on":1,"max":90},{"t":"w","s":60},{"t":"d","k":"t1-vuon/bom","on":0}]}
```

Các mã trong bản dịch:

| Phần | Mã |
|---|---|
| `tr` (KHI) | `s` cảm biến · `e` nút (`ev` 0 bất kỳ, 1 bấm, 2 bấm đúp, 3 giữ) · `d` thiết bị (`on` 1/0, bỏ trống = đổi) · `t` giờ |
| `cd` (NẾU) | `s` cảm biến · `d` thiết bị · `w` khung giờ |
| `do` (THÌ) | `d` thiết bị (`on` 1 bật, 0 tắt, 2 đảo, `max` = tự tắt sau N giây) · `w` chờ · `n` thông báo (`l` mức, `ti` tiêu đề, `x` nội dung) |

Kịch bản được dịch sẵn thành danh sách lệnh, nên ESP không cần biết kịch bản.

## ESP-NOW (trung tâm ↔ ESP phòng)

ESP bản cũ không biết 3 gói tin mới (`hg_msgs.h`) nên tự bỏ qua:

| Gói | Hướng | Nội dung |
|---|---|---|
| `MSG_SENSORS_CFG` (13) | trung tâm → phòng | Danh sách cảm biến (CRC32). ESP phòng lưu flash: mất trung tâm vẫn đọc tiếp |
| `MSG_SENSOR` (14) | phòng → trung tâm | Giá trị (tối đa 3 số) hoặc sự kiện nút |
| `MSG_SENSOR_INFO` (15) | phòng → trung tâm | Gửi kèm mỗi heartbeat: CRC đang giữ + cảm biến nào đọc được. Trung tâm thấy CRC lệch thì gửi lại danh sách |
