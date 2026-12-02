# 🪜 Đèn cầu thang thông minh

Mỗi bậc cầu thang có 1 dải LED đơn sắc. ESP32-C3 điều khiển từng bậc sáng lần lượt, tự bật khi có người, tự tắt, có chế độ ban đêm.

## 🧩 Linh kiện

| Linh kiện | Số lượng | Vai trò |
|---|---|---|
Nhà có **2 cầu thang × 13 bậc** → làm **2 bộ giống hệt nhau**, mỗi cầu thang 1 ESP riêng (vd ESP số 6 và số 7). Bảng dưới là cho **1 cầu thang**.

| Linh kiện | Số lượng | Vai trò |
|---|---|---|
| ESP32-C3 Super Mini | 1 | Bộ não của cầu thang (nạp code chung "node", đặt số bằng `tools\nap-esp-moi.bat`) |
| Mạch mở rộng I2C: **PCA9685** (khuyên dùng, địa chỉ 0x40) hoặc **MCP23017** (địa chỉ 0x20) | 1 (≤ 16 bậc) | 16 ngõ ra điều khiển 16 bậc, chỉ tốn 2 chân ESP |
| Module MOSFET D4184 | **1 cái mỗi bậc** | Đóng/ngắt (và chỉnh sáng) dải LED của bậc đó |
| LED dây vàng 12V, 1 m mỗi bậc (≤ 1 A) | 13 | Ánh sáng |
| Nguồn tổ ong 12V | 1 (15 A dùng chung 2 cầu thang) | Nguồn cho LED |
| Mạch hạ áp 12V → 5V (buck) | 1 | Nguồn cho ESP + mạch mở rộng + cảm biến |
| Cảm biến khoảng cách **VL53L0X** | 2 | 1 con ở chân, 1 con ở đầu cầu thang: biết người **đi lên** hay **đi xuống** |

> PCA9685 cho đèn LED chạy ở **~1 kHz**. Servo cần 50 Hz → **đừng** cắm servo chung 1 mạch PCA9685 với đèn cầu thang.

### PCA9685 hay MCP23017?

| | MCP23017 (bạn đang có) | PCA9685 (khuyên dùng) |
|---|---|---|
| Mỗi bậc | Chỉ **bật / tắt** | **Chỉnh sáng 0–100%** (PWM) |
| Hiệu ứng chạy lên/xuống/từ giữa | ✅ | ✅ (mượt hơn, mờ dần từng bậc) |
| Cảm biến, hẹn giờ, đèn dẫn đường | ✅ | ✅ |
| Chỉnh độ sáng, hiệu ứng thở | ❌ | ✅ |
| Ban đêm sáng dịu, đèn nền buổi tối | ❌ | ✅ |
| Cách nối | I2C (SDA, SCL) | I2C (SDA, SCL), **giống hệt** |

Đổi loại mạch trong app: **Cài đặt → Phòng & thiết bị → Đèn cầu thang → Mạch điều khiển**. App tự ẩn/hiện các tính năng cho đúng loại mạch.

## 🔌 Sơ đồ đấu dây

```
 Nguồn tổ ong 12V
  (+12V) ──────────┬──────────────┬───── ... ──┐
                   │              │            │
               LED bậc 1      LED bậc 2     LED bậc N         (dây + của LED)
                   │              │            │              (dây − của LED ↓)
               D4184 #1       D4184 #2      D4184 #N          ← chân PWM/TRIG nối mạch mở rộng
                   │              │            │                 (kênh 0, 1, ... N-1)
  (GND)  ──────────┴──────────────┴──── ... ───┴──── GND CHUNG (nguồn 12V, ESP, mạch mở rộng)

 ESP32-C3                  PCA9685 / MCP23017            VL53L0X DƯỚI     VL53L0X TRÊN
  5V (từ buck) ──────────   (PCA9685: chân V+ nếu cần)    VIN              VIN
  3V3  ──────────────────   VCC
  GND  ──────────────────   GND ────────────────────────  GND              GND
  GPIO 20 (SDA) ─────────   SDA ────────────────────────  SDA              SDA
  GPIO 21 (SCL) ─────────   SCL ────────────────────────  SCL              SCL
  GPIO 4  ───────────────────────────────────────────────  XSHUT
  GPIO 3  ────────────────────────────────────────────────────────────────  XSHUT
                            (MCP23017: A0, A1, A2 → GND, RESET → 3V3)
```

- Mỗi module D4184: **DC+/DC−** nối nguồn 12V, **OUT+/OUT−** nối dải LED, **PWM/TRIG + GND** nối kênh của mạch mở rộng và GND chung.
- **Bậc 1 (dưới cùng) = cổng 0** của mạch mở rộng (PCA9685 kênh 0 / MCP23017 GPA0), bậc 2 = cổng 1 … bậc 9 = GPB0 (MCP23017).
- Chân đã chốt trong firmware: I2C **20/21** (giống mọi ESP phòng), XSHUT **4** (cảm biến dưới) và **3** (cảm biến trên). Sửa ở `firmware/include/hg_config.h` nếu cần. Vì vậy trên ESP cầu thang **đừng gán thiết bị khác vào kênh 1, 2**.
- 2 cảm biến cùng địa chỉ gốc 0x29: firmware bật lần lượt từng con bằng chân XSHUT rồi đổi thành **0x30** (dưới) và **0x31** (trên).
- **Bắt buộc nối GND chung** giữa nguồn 12V, ESP và mạch mở rộng.

### Đi dây I2C dài tới cảm biến (quan trọng)

Cảm biến đầu trên cách ESP 3–4 m. I2C vốn chỉ dành cho dây ngắn, nên:
- Đặt **ESP + mạch mở rộng ở giữa cầu thang** (khoảng bậc 6–7) để 2 dây cảm biến dài bằng nhau (~2 m).
- Dùng **cáp mạng (Cat5/Cat6)**: SDA đi chung cặp xoắn với GND, SCL đi chung cặp xoắn với GND, cặp còn lại cho nguồn 5V + XSHUT.
- Firmware đã chạy I2C chậm (**100 kHz**) và bỏ lệnh sau 20 ms nếu dây lỏng (không treo).
- Vẫn lỗi (log báo cảm biến không trả lời): thêm điện trở kéo lên **2,2 kΩ** từ SDA, SCL lên 3V3 ở phía ESP; hoặc gắn module tăng cự ly I2C (P82B715).

### Gắn cảm biến VL53L0X

- Gắn trên tường / lan can ở **bậc dưới cùng** và **bậc trên cùng**, cao ~**70–90 cm** (ngang hông), **chiếu ngang** qua bề rộng cầu thang.
- Lúc khởi động ESP tự **học khoảng cách bình thường** (tới tường / lan can đối diện, tối đa 2 m). Người đi qua làm khoảng cách ngắn hẳn (< 70% và hụt hơn 12 cm) → coi là có người.
- Có đồ vật mới chắn cố định quá 1 phút → ESP tự học lại khoảng cách.
- Không có / hỏng cảm biến: cầu thang vẫn bật tắt bằng app; ESP tự thử lại mỗi 30 giây và báo vào **Nhật ký lỗi**.
- Gõ `info` trong Serial Monitor để xem khoảng cách mỗi cảm biến đang đo (dùng khi chỉnh chỗ gắn).

## ⚡ Chọn nguồn

```
Công suất cần = số bậc × chiều dài LED mỗi bậc (m) × công suất LED (W/m, ghi trên cuộn LED)
Nguồn tổ ong  ≥ Công suất cần × 1.3   (chừa 30% cho nguồn mát, bền)
```

Ví dụ: 15 bậc × 0,8 m × 5 W/m = 60 W → chọn nguồn **12V ≥ 80W (khoảng 7A)**.

**Nhà mình:** 2 cầu thang × 13 bậc × 1 A = **26 A** nếu tất cả sáng 100% cùng lúc, nhưng nguồn chỉ **15 A**. Firmware chia mỗi ESP tối đa **7,5 A** (`HG_STAIRS_BUDGET_MA` trong `hg_config.h`):
- **PCA9685**: tự giảm đều độ sáng khi vượt (13 bậc 100% → còn khoảng 58%). Không bao giờ quá tải.
- **MCP23017** (chỉ bật/tắt): **không giảm được**. 13 bậc sáng = 13 A mỗi cầu thang → 2 cầu thang cùng sáng sẽ quá 15 A. ESP chỉ báo vào Nhật ký lỗi. Đo dòng thật của dải LED (thường thấp hơn 1 A); nếu thật sự gần 1 A thì dùng **mỗi cầu thang 1 nguồn 15 A**, hoặc đổi sang PCA9685.
- LED thật ăn ít hơn 1 A/m? Sửa `HG_STAIRS_STEP_MA` cho đúng, firmware sẽ cho sáng mạnh hơn.

> ⚠️ Nguồn tổ ong có **cọc 220V để hở**. Phải đặt trong hộp kín, có cầu chì, nối đất nếu có. Phần đấu điện 220V nên nhờ người lớn hoặc thợ điện làm cùng.

## 🧠 Cách hoạt động (logic chạy trên ESP cầu thang)

| Tính năng | Cách chạy |
|---|---|
| **Bật / tắt** | Các bậc sáng lần lượt theo hiệu ứng, cách nhau "tốc độ" ms |
| **Hiệu ứng** | Theo hướng đi · Chạy lên · Chạy xuống · Từ giữa ra · Cùng lúc · Thở (cần PCA9685) |
| **Độ sáng** | PCA9685 chỉnh PWM từng bậc. MCP23017 luôn sáng hết cỡ |
| **Tự bật khi có người** | Cảm biến dưới báo → sáng từ dưới lên; cảm biến trên báo → sáng từ trên xuống (hiệu ứng "Theo hướng đi"). Người đi tới đầu kia: không tính là lượt mới. Còn người đứng trước cảm biến thì chưa tắt. Hết người X giây → tắt theo cùng hướng |
| **Mất kết nối trung tâm** | Vẫn tự chạy theo cảm biến với cài đặt đã lưu. Giờ (ban đêm, đèn nền) vẫn đúng nếu đã nhận giờ từ trung tâm trước đó; mất điện + mất trung tâm thì chưa biết giờ → coi như ban ngày |
| **Mất điện có lại** | Cầu thang luôn bắt đầu ở trạng thái **tắt** (không tự sáng lại) |
| **Hẹn giờ tắt** | Bật bằng tay (app/kịch bản) → tự tắt sau N phút |
| **Ban đêm** | Trong khung giờ (vd 22:00–06:00): bật sáng dịu (PCA9685) và bậc đầu, bậc cuối, cứ 3 bậc 1 bậc luôn sáng làm đèn dẫn đường |
| **Đèn nền buổi tối** | Từ lúc mặt trời lặn đến giờ cài đặt: cả cầu thang sáng rất mờ (cần PCA9685) |

Mọi cài đặt được app gửi xuống và **lưu trong ESP**: tắt điện thoại, mất Internet, cầu thang vẫn chạy đúng.

## 🕒 ESP lấy giờ ở đâu?

- **ESP trung tâm (ESP32-S3)** vào WiFi nhà → lấy giờ chuẩn từ Internet (máy chủ thời gian **NTP**, múi giờ **GMT+7**) lúc khởi động và định kỳ.
- **ESP cầu thang** không cần vào Internet: ESP trung tâm **gửi giờ xuống qua ESP-NOW mỗi phút**.
- **Giờ mặt trời lặn**: ESP tự tính từ ngày tháng + toạ độ nhà (công thức thiên văn, không cần mạng). Thêm `"location": { "lat": ..., "lon": ... }` vào `config/home.json` để chính xác hơn.
- **Mất Internet**: ESP vẫn chạy giờ bằng đồng hồ bên trong (lệch vài giây mỗi ngày). Nếu **vừa mất điện vừa mất mạng**, ESP chưa biết giờ cho tới khi có mạng → muốn chắc chắn thì gắn thêm module **RTC DS3231** (có pin nuôi).
- Đếm ngược kiểu "tắt sau 30 giây / 15 phút" **không cần biết giờ**, ESP tự đếm.
