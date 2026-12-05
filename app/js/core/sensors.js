// =============================================================
// SENSORS - danh mục cảm biến + cách hiểu giá trị (app <-> firmware)
// -------------------------------------------------------------
// Người dùng chỉ chọn "loại cảm biến" (vd PIR HC-SR501) + chân cắm:
// app tự điền driver, cờ, hiệu chỉnh. Firmware có 10 driver chung
// (hg_sensors.cpp) nên thêm loại mới = thêm 1 dòng ở đây, không sửa firmware.
// Định dạng gửi xuống ESP + kênh MQTT: docs/tu-dong.md
// =============================================================

/** Cờ giống hg_msgs.h (SF_*). */
export const SF = { INVERT: 1, PULLUP: 2, PULLDOWN: 4, PRESS: 8 };

/** Sự kiện nút (SE_* trong firmware). */
export const EVENTS = { 0: 'bất kỳ', 1: 'bấm 1 lần', 2: 'bấm đúp', 3: 'giữ lâu' };

const TEMP = { label: 'Nhiệt độ', unit: '°C', dec: 1 };
const HUM = { label: 'Độ ẩm', unit: '%', dec: 0 };

/**
 * Mỗi loại:
 *   label, icon, group, driver (tên driver firmware), pins: ['pin'] | ['pin','pin2'] | [] (I2C)
 *   adc: chân phải đọc được analog   xshut: chân XSHUT không bắt buộc (VL53L0X)
 *   flags, a, b, mode: mặc định gửi xuống ESP
 *   values: [{label, unit, dec}]  binary: {1: 'chữ khi bật', 0: 'chữ khi tắt'}  press: kiểu nút (sự kiện)
 */
export const SENSOR_TYPES = {
    pir: { label: 'PIR HC-SR501 (chuyển động)', short: 'PIR', icon: 'fa-person-walking', group: 'Phát hiện người', driver: 'digital', pins: ['pin'], flags: 0, a: 100,
        binary: { 1: 'Có người', 0: 'Không có người' }, hint: 'Chân OUT của PIR. Vặn 2 chiết áp: thời gian giữ ngắn nhất, độ nhạy vừa phải.' },
    radar: { label: 'Radar RCWL-0516 / LD2410 (chân OUT)', short: 'Radar', icon: 'fa-satellite-dish', group: 'Phát hiện người', driver: 'digital', pins: ['pin'], flags: 0, a: 100,
        binary: { 1: 'Có người', 0: 'Không có người' }, hint: 'Radar xuyên được vách mỏng, thấy cả người ngồi yên (LD2410).' },
    vl53l0x: { label: 'VL53L0X (khoảng cách laser)', short: 'VL53L0X', icon: 'fa-ruler-horizontal', group: 'Phát hiện người', driver: 'vl53l0x', pins: [], xshut: true, near: 10,
        values: [{ label: 'Khoảng cách', unit: 'mm', dec: 0 }], hint: 'Cắm I2C (SDA/SCL). Nhiều con VL53L0X trên 1 ESP: con nào cũng phải nối chân XSHUT.' },
    hcsr04: { label: 'HC-SR04 (siêu âm)', short: 'HC-SR04', icon: 'fa-wave-square', group: 'Phát hiện người', driver: 'ultrasonic', pins: ['pin', 'pin2'], pinNames: ['TRIG', 'ECHO'], near: 1,
        values: [{ label: 'Khoảng cách', unit: 'cm', dec: 0 }], hint: 'ECHO ra 5V: nối qua cầu chia áp (1k + 2k) trước khi vào ESP.' },

    touch: { label: 'Chạm TTP223 (kiểu nút)', short: 'Chạm', icon: 'fa-hand-pointer', group: 'Nút & công tắc', driver: 'digital', pins: ['pin'], flags: SF.PRESS, a: 30, press: true,
        hint: 'Báo: bấm 1 lần / bấm đúp / giữ lâu. Dùng làm công tắc cảm ứng.' },
    button: { label: 'Nút nhấn (nối xuống GND)', short: 'Nút', icon: 'fa-circle-dot', group: 'Nút & công tắc', driver: 'digital', pins: ['pin'], flags: SF.PRESS | SF.PULLUP | SF.INVERT, a: 40, press: true,
        hint: '1 chân nút vào GPIO, chân kia vào GND. Không cần điện trở.' },
    switch: { label: 'Công tắc gạt (nối xuống GND)', short: 'Công tắc', icon: 'fa-toggle-on', group: 'Nút & công tắc', driver: 'digital', pins: ['pin'], flags: SF.PULLUP | SF.INVERT, a: 40,
        binary: { 1: 'Bật', 0: 'Tắt' } },
    door: { label: 'Công tắc từ cửa / cửa sổ (reed)', short: 'Cửa', icon: 'fa-door-open', group: 'Nút & công tắc', driver: 'digital', pins: ['pin'], flags: SF.PULLUP, a: 80,
        binary: { 1: 'Đang mở', 0: 'Đã đóng' }, hint: '1 dây vào GPIO, 1 dây vào GND. Cửa đóng (nam châm sát) = mạch đóng.' },
    float: { label: 'Phao mực nước (công tắc)', short: 'Phao', icon: 'fa-water', group: 'Nước & đất', driver: 'digital', pins: ['pin'], flags: SF.PULLUP | SF.INVERT, a: 300,
        binary: { 1: 'Có nước', 0: 'Cạn' }, hint: 'Nếu báo ngược (cạn mà hiện "có nước"): bật "Đảo giá trị".' },
    rainD: { label: 'Cảm biến mưa (chân D0)', short: 'Mưa', icon: 'fa-cloud-rain', group: 'Nước & đất', driver: 'digital', pins: ['pin'], flags: SF.INVERT, a: 500,
        binary: { 1: 'Đang mưa', 0: 'Khô' } },
    leak: { label: 'Phát hiện rò nước (chân D0)', short: 'Rò nước', icon: 'fa-droplet', group: 'Nước & đất', driver: 'digital', pins: ['pin'], flags: SF.INVERT, a: 300,
        binary: { 1: 'Có nước rò', 0: 'Khô' } },
    soil: { label: 'Độ ẩm đất (chân A0)', short: 'Độ ẩm đất', icon: 'fa-seedling', group: 'Nước & đất', driver: 'analog', pins: ['pin'], adc: true, a: 3000, b: 1300,
        values: [{ label: 'Độ ẩm đất', unit: '%', dec: 0 }], calib: true, hint: 'Hiệu chỉnh: số đo lúc KHÔ (để ngoài không khí) và lúc ƯỚT (nhúng cốc nước).' },
    waterA: { label: 'Mực nước (chân S, analog)', short: 'Mực nước', icon: 'fa-glass-water', group: 'Nước & đất', driver: 'analog', pins: ['pin'], adc: true, a: 0, b: 2000,
        values: [{ label: 'Mực nước', unit: '%', dec: 0 }], calib: true },
    rainA: { label: 'Cảm biến mưa (chân A0)', short: 'Mưa (A0)', icon: 'fa-cloud-showers-heavy', group: 'Nước & đất', driver: 'analog', pins: ['pin'], adc: true, a: 4095, b: 1000,
        values: [{ label: 'Độ ướt', unit: '%', dec: 0 }], calib: true },

    dht22: { label: 'DHT22 / AM2302 (nhiệt + ẩm)', short: 'DHT22', icon: 'fa-temperature-half', group: 'Nhiệt độ & không khí', driver: 'dht', mode: 22, pins: ['pin'], values: [TEMP, HUM] },
    dht11: { label: 'DHT11 (nhiệt + ẩm)', short: 'DHT11', icon: 'fa-temperature-half', group: 'Nhiệt độ & không khí', driver: 'dht', mode: 11, pins: ['pin'], values: [TEMP, HUM] },
    sht3x: { label: 'SHT30 / SHT31 (nhiệt + ẩm, I2C)', short: 'SHT3x', icon: 'fa-temperature-half', group: 'Nhiệt độ & không khí', driver: 'sht3x', pins: [], values: [TEMP, HUM] },
    aht: { label: 'AHT10 / AHT20 (nhiệt + ẩm, I2C)', short: 'AHT', icon: 'fa-temperature-half', group: 'Nhiệt độ & không khí', driver: 'aht', pins: [], values: [TEMP, HUM] },
    bme280: { label: 'BME280 / BMP280 (nhiệt, ẩm, áp suất, I2C)', short: 'BME280', icon: 'fa-gauge', group: 'Nhiệt độ & không khí', driver: 'bme280', pins: [],
        values: [TEMP, HUM, { label: 'Áp suất', unit: 'hPa', dec: 0 }], hint: 'BMP280 không đo độ ẩm (ô độ ẩm để trống).' },
    ds18b20: { label: 'DS18B20 (nhiệt độ, dây chống nước)', short: 'DS18B20', icon: 'fa-temperature-low', group: 'Nhiệt độ & không khí', driver: 'ds18b20', pins: ['pin'], values: [TEMP],
        hint: 'Cần điện trở 4,7kΩ nối chân DATA lên 3,3V.' },
    gas: { label: 'Khí gas / khói MQ-2, MQ-135 (A0)', short: 'Khí gas', icon: 'fa-smog', group: 'Nhiệt độ & không khí', driver: 'analog', pins: ['pin'], adc: true, a: 0, b: 4095,
        values: [{ label: 'Nồng độ', unit: '%', dec: 0 }], calib: true, hint: 'MQ cần làm nóng 1–2 phút sau khi cấp điện mới đo đúng. Chân A0 ra 5V: nối qua cầu chia áp.' },
    ldr: { label: 'Quang trở LDR (ánh sáng, A0)', short: 'Ánh sáng', icon: 'fa-sun', group: 'Ánh sáng', driver: 'analog', pins: ['pin'], adc: true, a: 0, b: 4095,
        values: [{ label: 'Ánh sáng', unit: '%', dec: 0 }], calib: true, hint: 'Số càng lớn càng sáng. Nếu ngược: đổi 2 số hiệu chỉnh cho nhau.' },
    bh1750: { label: 'BH1750 (độ rọi lux, I2C)', short: 'BH1750', icon: 'fa-sun', group: 'Ánh sáng', driver: 'bh1750', pins: [], values: [{ label: 'Độ rọi', unit: 'lux', dec: 0 }] },

    digital: { label: 'Chân vào bật/tắt bất kỳ', short: 'Digital', icon: 'fa-toggle-off', group: 'Khác', driver: 'digital', pins: ['pin'], flags: 0, a: 50,
        binary: { 1: 'Bật', 0: 'Tắt' } },
    analog: { label: 'Chân analog bất kỳ (số thô 0–4095)', short: 'Analog', icon: 'fa-chart-line', group: 'Khác', driver: 'analog', pins: ['pin'], adc: true, a: 0, b: 0,
        values: [{ label: 'Giá trị', unit: '', dec: 0 }], calib: true }
};

/** Chân cắm cảm biến được (giống luật trong hg_sensors.cpp). */
export const SENSOR_PINS = {
    'ESP32-C3': { all: [0, 1, 3, 4, 5, 6, 7, 10], adc: [0, 1, 3, 4] },
    'ESP32-S3': { all: [1, 2, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47], adc: [1, 2, 4, 5, 6, 7, 10] }
};

export const typeOf = sensor => SENSOR_TYPES[sensor?.type] || SENSOR_TYPES.digital;

const PRESENT = { 1: 'Có người', 0: 'Không có người' };

/**
 * Cảm biến khoảng cách có đặt "báo có người khi gần hơn X cm" (sensor.near):
 * thêm 1 giá trị ảo 2 trạng thái Có người / Không -> dùng như PIR trong luật và mẫu.
 * near ở danh mục = số đơn vị đo trong 1 cm (VL53L0X đo mm: 10, HC-SR04 đo cm: 1).
 */
export const nearOf = sensor => (typeOf(sensor).near && Number(sensor?.near) > 0 ? Number(sensor.near) : 0);

/** Các giá trị đọc được của 1 cảm biến (để chọn trong luật). */
export function valuesOf(sensor) {
    const t = typeOf(sensor);
    if (t.press) return [];
    if (t.binary) return [{ label: 'Trạng thái', unit: '', dec: 0, binary: t.binary }];
    const near = nearOf(sensor);
    return near ? [...(t.values || []), { label: `Có người (gần hơn ${near} cm)`, unit: '', dec: 0, binary: PRESENT, near: true }] : (t.values || []);
}

/** Vị trí giá trị 2 trạng thái (Có người / Đang mở...) của cảm biến, -1 nếu không có. */
export const binaryIndex = sensor => valuesOf(sensor).findIndex(v => v.binary);

/** Chữ hiện giá trị: "Có người", "24.5 °C · 61 %", "–". */
export function formatValue(sensor, data) {
    const t = typeOf(sensor);
    if (!data || data.ok === 0 || !Array.isArray(data.v)) return t.press ? 'Chờ bấm' : '–';
    if (t.press) return 'Sẵn sàng';
    if (t.binary) return t.binary[data.v[0] ? 1 : 0];
    const near = nearOf(sensor);
    if (near && Number.isFinite(data.v[0])) return `${PRESENT[data.v[0] < near * t.near ? 1 : 0]} · ${(data.v[0] / t.near).toFixed(0)} cm`;
    return (t.values || []).map((m, i) => {
        const x = data.v[i];
        return x === null || x === undefined || Number.isNaN(x) ? null : `${Number(x).toFixed(m.dec)}${m.unit ? ' ' + m.unit : ''}`;
    }).filter(Boolean).join(' · ') || '–';
}

/** Chân GPIO các thiết bị (servo / relay) trên ESP đang dùng. */
export function devicePins(home, nodeId, channelPins) {
    const board = home.nodes.get(nodeId)?.board || 'ESP32-C3';
    const pins = channelPins[board] || [];
    const used = new Map();
    home.allDevices.forEach(d => {
        if (d.node === nodeId && d.type !== 'stairs' && d.ch >= 1 && d.ch <= 8) used.set(pins[d.ch - 1], d.name);
        if (d.node === nodeId && d.type === 'stairs' && board === 'ESP32-C3') { used.set(4, `${d.name} (XSHUT)`); used.set(3, `${d.name} (XSHUT)`); }
    });
    return used;
}

/** Danh sách cảm biến gọn cho 1 ESP (gửi kèm bảng kênh hg/node/<số>/config). */
export function nodeSensors(sensors, nodeId) {
    return sensors.filter(s => s.node === nodeId).slice(0, 8).map(s => {
        const t = typeOf(s);
        const flags = (t.flags || 0) ^ (s.invert ? SF.INVERT : 0);
        const out = { k: s.id, n: s.name, t: t.driver };
        if (Number.isInteger(s.pin)) out.p = s.pin;
        if (Number.isInteger(s.pin2)) out.p2 = s.pin2;
        if (flags) out.f = flags;
        if (t.mode) out.m = t.mode;
        if (t.driver === 'analog') { out.a = s.a ?? t.a ?? 0; out.b = s.b ?? t.b ?? 0; }
        else if (t.driver === 'digital' && (s.debounce ?? t.a)) out.a = s.debounce ?? t.a;
        if (s.period) out.pe = s.period;
        if (s.addr) out.ad = s.addr;
        return out;
    });
}
