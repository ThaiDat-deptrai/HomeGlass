# Thông báo lên "đảo" + đồng bộ ghi chú (IslandDrop ↔ Atoll)

Tài liệu chung cho 3 phần mềm:
- **HomeGlass** (nhà thông minh, repo này): ESP trung tâm gửi thông báo.
- **IslandDrop** (Dynamic Island trên Android, Java không AndroidX).
- **Atoll** (Dynamic Island trên Windows, C#/WPF).

Phần 1 là thông báo **tức thì** qua máy chủ MQTT của nhà. Phần 2 là đồng bộ dữ liệu **ít đổi** (ghi chú, nhắc nhở, cài đặt) qua 1 kho GitHub riêng tư. Git **không** dùng cho thông báo tức thì.

Quy tắc an toàn chung: **không bao giờ** đưa mật khẩu MQTT hay mã GitHub vào kho code, vào log, vào thông báo lỗi. Chỉ lưu trên máy (Android: SharedPreferences riêng của app; Windows: mã hóa bằng DPAPI `ProtectedData`, phạm vi CurrentUser). Thêm kết nối mạng mới thì ghi vào `PRIVACY.md` của app đó.

---

## Phần 1: Thông báo tức thì (MQTT)

### Kết nối
| Mục | Giá trị |
|---|---|
| Máy chủ | Người dùng **tự nhập trong cài đặt app** (nhà hiện dùng `ice11186.ala.asia-southeast1.emqxsl.com`, EMQX Cloud Serverless). App đảo **không ghi cứng** địa chỉ trong mã nguồn công khai |
| Cổng | **8883** (MQTT qua TLS). Chứng chỉ máy chủ thuộc DigiCert Global Root G2: Android và Windows tin sẵn, không cần nhúng chứng chỉ |
| Tài khoản | **`island`**, mật khẩu do người dùng đặt trên EMQX và tự nhập vào app. Tài khoản này **chỉ đọc** (xem "Phân quyền" dưới) |
| Client ID | `island-android-<6 ký tự ngẫu nhiên>` / `island-win-<6 ký tự ngẫu nhiên>` (không chứa tên hay thông tin cá nhân) |
| Phiên | MQTT 3.1.1, `clean session = true` |
| Giữ kết nối | Android: keepalive **240 giây** (đỡ tốn pin, vẫn dưới thời gian NAT của nhà mạng). Windows: 60 giây |
| Kênh nghe | **chỉ** `hg/notify` (QoS 0 hoặc 1; nhận QoS 1 thì phải trả PUBACK) |

Giới hạn máy chủ miễn phí: mỗi máy tối đa 10 kênh nghe và 10 tin gửi/giây. Đảo chỉ nghe 1 kênh, không gửi gì, nên không bao giờ chạm giới hạn.

### Tin thông báo (`hg/notify`, không giữ lại)
```json
{"v":1,"id":"9f3a12c4","level":"warn","cat":"offline","title":"ESP 2","text":"Mất kết nối hơn 2 phút","ts":1764730000}
```
| Trường | Ý nghĩa |
|---|---|
| `v` | Phiên bản giao thức (1). Gặp số lớn hơn: vẫn đọc các trường quen, bỏ qua trường lạ |
| `id` | Mã tin. Đảo nhớ ~20 mã gần nhất, gặp lại thì bỏ (tin gửi lặp do mạng) |
| `level` | `info` / `warn` / `alarm` (cách hiện: bảng dưới). Giá trị lạ: coi như `info` |
| `cat` | Loại, để chọn biểu tượng: `offline`, `online`, `hot`, `error`, `ota`, `light`; sau này có cảm biến: `motion`, `door`, `bell`, `smoke`, `leak`. Lạ: biểu tượng chung (ngôi nhà) |
| `title` | Tiêu đề ngắn: tên ESP hoặc tên thiết bị |
| `text` | Nội dung, tiếng Việt |
| `ts` | Giờ gửi (giây Unix). Có thể thiếu (ESP chưa có giờ). Tin cũ hơn 10 phút: bỏ qua |

### Cách hiện trên đảo
| level | Hiện | Rung | Đè lên nhạc / hẹn giờ |
|---|---|---|---|
| `info` | 4 giây | Không | Không: xếp hàng sau nhạc **và** hẹn giờ / bấm giờ |
| `warn` | 10 giây | 1 nhịp ngắn | **Chen lên nhạc** đang phát (10 giây rồi trả lại nhạc); vẫn xếp hàng sau hẹn giờ / bấm giờ |
| `alarm` | Tới khi người dùng chạm tắt, tối đa 60 giây | Rung mạnh lặp lại | **Có**: che cả nhạc lẫn hẹn giờ / bấm giờ, tắt báo động xong thì trả lại |

Người dùng đã chốt: báo động **được đè** lên mọi thứ; cảnh báo (`warn`) **được chen** lên nhạc nhưng không chen hẹn giờ / bấm giờ (đổi ngày 2026-12-03).

### Kết nối lại, pin
- Một kết nối duy nhất, giữ trong dịch vụ nền đang chạy sẵn của app (Android: `DropService`).
- Mất kết nối: thử lại sau 2 giây, rồi tăng dần tới tối đa 5 phút. Có mạng lại (Android: `ConnectivityManager.NetworkCallback`): thử ngay.
- Máy chủ từ chối tài khoản (CONNACK mã 4 hoặc 5): **dừng thử**, hiện "Sai tài khoản thông báo nhà" trong cài đặt (không thử liên tục).
- Đảo không gửi gì lên máy chủ (tài khoản chỉ đọc cũng không cho gửi).

### Phân quyền trên EMQX (người dùng làm 1 lần)
1. **Access Control → Authentication → + Add**: tài khoản `island`, đặt mật khẩu.
2. **Access Control → Client Authorization** (hoặc "Authorization"), tab **Username**, thêm 2 dòng:
   - `island` · chủ đề `#` · **Publish** · **Deny**: không gửi được gì, kể cả lệnh bật tắt đèn.
   - `island` · chủ đề `hg/node/+/tgcmd` · **Subscribe** · **Deny**: không đọc được kênh cài bot Telegram (có mã bot).
3. Không thêm luật cho tài khoản khác (`app-dat`, `esp-gia-lap` giữ toàn quyền). **Đừng** thêm luật "All Users" chặn `#` (sẽ chặn cả nhà).

Thử lại bằng MQTTX: đăng nhập `island` → nghe `hg/notify` được; gửi tin lên bất kỳ kênh nào phải bị từ chối.

### Tài khoản ĐIỀU KHIỂN cho đảo (IslandDrop 1.8: bật tắt đèn trong bảng đảo)
Tách riêng với `island` (chỉ đọc). Gợi ý tên: **`island-ctl`**, mật khẩu riêng.
- Đảo nghe: `hg/notify`, `hg/node/+/config` (lấy `k`, `n`; bỏ `a:"stairs"`), `hg/dev/+/+/state`.
- Đảo gửi **chỉ** `hg/dev/<k>/set` `{"v":1,"on":true|false}` khi người dùng chạm; đổi màu khi có `state`, quá 4 giây không có thì báo "Không phản hồi" (đúng quy tắc vàng ở `giao-thuc.md`).

Luật EMQX (tab **Username**, 1 dòng `island-ctl`, nhiều hàng). Máy chủ mặc định "cho phép hết", và thứ tự giữa các luật cùng tên không chắc chắn, nên **chỉ dùng luật CHẶN, không chồng lên chủ đề được phép**:

| Topic | Action | Permission | Chặn gì |
|---|---|---|---|
| `hg/node/#` | Publish | Deny | gửi bảng kênh, lệnh khởi động lại / xóa cấu hình, cập nhật firmware, cài bot |
| `hg/home/#` | Publish | Deny | sửa cấu hình nhà, kịch bản, lịch hẹn |
| `hg/notify` | Publish | Deny | giả thông báo |
| `hg/dev/+/+/cfg` | Publish | Deny | đổi cài đặt thiết bị (cầu thang) |
| `hg/dev/+/+/state` | Publish | Deny | giả trạng thái đèn |
| `hg/dev/+/+/attrs` | Publish | Deny | giả cài đặt thiết bị |
| `hg/dev/+/+/event` | Publish | Deny | giả sự kiện cảm biến |
| `hg/node/+/tgcmd` | Subscribe | Deny | đọc mã bot Telegram |

Còn lại đúng 1 việc được gửi: `hg/dev/+/+/set` (bật / tắt). Mất điện thoại: vào EMQX xóa / đổi mật khẩu `island-ctl` là xong, tài khoản khác không ảnh hưởng.

### ESP trung tâm gửi khi nào (firmware 0.4.1)
Cùng những lúc bot Telegram nhắn (cùng chống lặp 10 phút / loại):
| Sự kiện | level | cat |
|---|---|---|
| ESP phòng mất kết nối hơn 2 phút | warn | offline |
| ESP phòng có lại | info | online |
| Chip quá nóng | warn | hot |
| Lỗi (servo kẹt, sụt áp, khởi động lại bất thường...) | warn | error |
| Cập nhật firmware xong / lỗi | info / warn | ota |
| Đèn bật quá N giờ | info | light |
| (sau này) cửa mở, chuông, khói, rò nước | alarm | door / bell / smoke / leak |

Mất máy chủ MQTT thì tất nhiên không gửi được lên đảo: lúc đó chỉ còn bot Telegram.

---

## Phần 2: Đồng bộ ghi chú, nhắc nhở, cài đặt (GitHub riêng tư)

### Chuẩn bị (người dùng làm 1 lần)
1. Tạo kho GitHub **Private**, vd `island-sync` (để trống hoặc chỉ có README).
2. Tạo **fine-grained personal access token**: *Repository access* = **Only select repositories** → chỉ `island-sync`; *Permissions* → **Contents: Read and write** (Metadata: Read tự có). Đặt hạn dùng (vd 1 năm).
3. Dán **chủ kho / tên kho / mã** vào cài đặt đồng bộ của từng app. Không ai nhập hộ, không gửi mã qua chat.

Dữ liệu nằm trên GitHub **không mã hóa** (người dùng đã chọn). Ghi rõ trong PRIVACY.md của 2 app.

### Cách gọi GitHub (không cần cài git)
Dùng GitHub REST API "Contents":
- Đọc: `GET https://api.github.com/repos/{chủ}/{kho}/contents/{file}` → `content` (base64) + `sha`. Mã 404 = file chưa có (coi như rỗng).
- Ghi: `PUT` cùng địa chỉ, thân `{"message":"sync <app>","content":"<base64>","sha":"<sha vừa đọc>"}` (file mới thì bỏ `sha`).
- Ghi bị từ chối do máy kia vừa ghi (mã **409** hoặc **422**): đọc lại → gộp lại → ghi lại, tối đa 3 lần.
- Header: `Authorization: Bearer <mã>`, `Accept: application/vnd.github+json`, `X-GitHub-Api-Version: 2022-11-28`, `User-Agent: IslandDrop-sync` (hoặc `Atoll-sync`; không ghi tên người dùng).
- Mã 401/403: dừng đồng bộ, báo "Mã GitHub hết hạn hoặc sai quyền" trong cài đặt.

### File trong kho (mỗi loại 1 file, UTF-8, JSON)
`notes.json`, `reminders.json`, `settings.json`; `clips.json` **chỉ khi** người dùng bật đồng bộ bộ nhớ tạm (mặc định **TẮT**).

```json
{"v":1,"items":[
  {"id":"1764730000123","text":"Mua tụ 1000uF","created":1764730000123,"updated":1764730000123,"deleted":false}
]}
```
| Loại | Trường riêng |
|---|---|
| notes | `text`, `created` |
| reminders | `text`, `due` (ms Unix), `done` (đã báo / đã xong) |
| settings | `value` (bất kỳ JSON); `id` = tên cài đặt. Chỉ đồng bộ các tên **cả 2 app cùng hiểu** (vd `accent`, `theme`), app gặp tên lạ thì giữ nguyên, không xóa |
| clips | `text`, `created` (tối đa 30 mục mới nhất) |

Trường chung: `id` (chuỗi, duy nhất; IslandDrop dùng số ms hiện có đổi ra chuỗi; Atoll thêm `Id` cho ghi chú / nhắc nhở cũ khi nâng cấp), `updated` (ms Unix, đổi mỗi lần sửa), `deleted` (true = đã xóa, giữ "bia mộ" **30 ngày** rồi mới bỏ hẳn, để máy kia biết mà xóa theo).

### Gộp (không bao giờ ghi đè cả file)
Với mỗi `id` có ở 1 trong 2 bên:
1. Chỉ 1 bên có → giữ.
2. Cả 2 bên có → giữ bản có `updated` **lớn hơn**; bằng nhau → giữ bản trên GitHub.
3. Bản giữ lại có `deleted: true` → xóa ở máy này, vẫn giữ bia mộ trong file tới khi đủ 30 ngày.

Sau khi gộp: lưu vào máy, rồi ghi lên GitHub **chỉ khi** nội dung khác bản vừa đọc (đỡ tạo commit thừa).

### Khi nào đồng bộ
- Vừa sửa xong: chờ 10 giây (gộp nhiều lần sửa) rồi đồng bộ.
- Mở app / bật máy.
- Mỗi 15 phút khi có mạng.
- Không có mạng: bỏ qua, lần sau đồng bộ (dữ liệu trong máy vẫn đầy đủ).

Giờ của 2 máy lệch vài giây không sao. Lệch nhiều (giờ máy sai) thì bản "mới hơn" có thể chọn sai: app nên dùng giờ hệ thống tự động.
