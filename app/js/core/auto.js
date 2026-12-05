// =============================================================
// AUTO - cảm biến + luật tự động "Khi ... Nếu ... Thì ..."
// -------------------------------------------------------------
// Lưu trên máy (localStorage) và đồng bộ qua kênh hg/home/auto (core/sync.js).
// Luật được DỊCH sẵn ra dạng gọn (compile) rồi gửi lên hg/home/rules:
// ESP trung tâm chạy luật (firmware/src/master/rules.cpp) -> tắt app vẫn chạy.
//
// Cảm biến: { id, name, type, room, node, pin, pin2, invert, a, b, debounce, period, addr }
// Luật:     { id, name, enabled, when: [..], if: [..], then: [..], days: [0..6], mode, cool }
//   when: { type: 'sensor', sensor, idx, op, v, hys, for }   cảm biến thỏa điều kiện (giữ đủ "for" giây)
//         { type: 'event', sensor, ev }                    nút / chạm: 0 bất kỳ, 1 bấm, 2 bấm đúp, 3 giữ
//         { type: 'device', device, on }                   thiết bị vừa bật (true) / tắt (false) / đổi (null)
//         { type: 'time', kind, time, offset }             đến giờ / mặt trời lặn / mọc
//   if:   { type: 'sensor', sensor, idx, op, v } | { type: 'device', device, on } | { type: 'window', a, b }
//   then: { type: 'device', device, do: 'on'|'off'|'toggle', max } | { type: 'scene', scene }
//         { type: 'wait', s } | { type: 'notify', level, title, text }
// Chi tiết: docs/tu-dong.md
// =============================================================

import { SENSOR_TYPES, typeOf, valuesOf, nearOf, binaryIndex } from './sensors.js';
import { slugify } from './homeData.js';

const KEY = 'hg.auto';
const ID_PATTERN = /^[a-z0-9]+(-[a-z0-9]+)*$/;

export const OPS = { '>': 'lớn hơn', '<': 'nhỏ hơn', '>=': 'từ', '<=': 'tới', '==': 'bằng', '!=': 'khác' };

const clone = x => JSON.parse(JSON.stringify(x));
const newId = prefix => `${prefix}${Date.now().toString(36)}${Math.random().toString(36).slice(2, 5)}`;

function load() {
    try {
        const d = JSON.parse(localStorage.getItem(KEY));
        return { sensors: Array.isArray(d?.sensors) ? d.sensors : [], rules: Array.isArray(d?.rules) ? d.rules : [] };
    } catch (e) {
        return { sensors: [], rules: [] };
    }
}

/** Kiểm tra 1 cảm biến. Trả về danh sách lỗi (rỗng = ổn). */
export function sensorProblems(s, home, all) {
    const out = [];
    const t = SENSOR_TYPES[s.type];
    if (!s.name?.trim()) out.push('Cảm biến chưa có tên');
    if (!t) out.push(`Loại cảm biến lạ: "${s.type}"`);
    if (!ID_PATTERN.test(s.id || '')) out.push(`Mã cảm biến không hợp lệ: "${s.id}"`);
    if (all.some(x => x !== s && x.id === s.id)) out.push(`Trùng mã cảm biến: "${s.id}"`);
    if (s.node === null || s.node === undefined || !home.nodes.has(s.node)) out.push(`"${s.name}" chưa gán ESP`);
    if (t) {
        t.pins.forEach(p => { if (!Number.isInteger(s[p])) out.push(`"${s.name}" chưa chọn chân ${p === 'pin2' ? (t.pinNames?.[1] || '2') : (t.pinNames?.[0] || '')}`.trim()); });
        if (t.pins.length === 2 && s.pin === s.pin2) out.push(`"${s.name}": 2 chân phải khác nhau`);
    }
    const sameNode = all.filter(x => x.node === s.node);
    if (sameNode.length > 8) out.push(`ESP ${s.node} có quá 8 cảm biến`);
    sameNode.forEach(x => {
        if (x === s) return;
        [s.pin, s.pin2].filter(Number.isInteger).forEach(p => {
            if (p === x.pin || p === x.pin2) out.push(`Chân GPIO${p} đang dùng cho "${x.name}"`);
        });
    });
    return out;
}

/** Dịch luật sang dạng gọn cho ESP trung tâm (rules.cpp). Cảnh / thiết bị không còn thì bỏ qua bước đó. */
export function compileRules(rules, { scenes, home, sensors }) {
    const byId = new Map(sensors.map(s => [s.id, s]));
    const sensorIds = new Set(byId.keys());
    // Giá trị ảo "Có người" của cảm biến khoảng cách -> so khoảng cách thật (đơn vị đo của cảm biến)
    const cmp = (x, trigger) => {
        const s = byId.get(x.sensor);
        const m = valuesOf(s)[x.idx || 0];
        if (!m?.near) return { i: x.idx || 0, op: x.op || '>', v: Number(x.v) || 0, ...(trigger ? { h: Number(x.hys) || 0 } : {}) };
        const scale = typeOf(s).near;
        const present = Number(x.v) === 1;
        return { i: 0, op: present ? '<' : '>=', v: nearOf(s) * scale, ...(trigger ? { h: 5 * scale } : {}) };
    };
    const okDev = key => home.devices.has(key);
    const time = t => ({ kind: t?.kind || 'time', time: t?.time || '00:00', offset: Number(t?.offset) || 0 });
    return rules.map(r => {
        const tr = (r.when || []).map(w => {
            if (w.type === 'sensor' && sensorIds.has(w.sensor)) return { t: 's', k: w.sensor, ...cmp(w, true), for: Number(w.for) || 0 };
            if (w.type === 'event' && sensorIds.has(w.sensor)) return { t: 'e', k: w.sensor, ev: Number(w.ev) || 0 };
            if (w.type === 'device' && okDev(w.device)) return w.on === null || w.on === undefined ? { t: 'd', k: w.device } : { t: 'd', k: w.device, on: w.on ? 1 : 0 };
            if (w.type === 'time') return { t: 't', ...time(w) };
            return null;
        }).filter(Boolean);
        const cd = (r.if || []).map(c => {
            if (c.type === 'sensor' && sensorIds.has(c.sensor)) return { t: 's', k: c.sensor, ...cmp(c, false) };
            if (c.type === 'device' && okDev(c.device)) return { t: 'd', k: c.device, on: c.on ? 1 : 0 };
            if (c.type === 'window') return { t: 'w', a: time(c.a), b: time(c.b) };
            return null;
        }).filter(Boolean);
        const steps = [];
        (r.then || []).forEach(a => {
            if (a.type === 'device' && okDev(a.device)) {
                const s = { t: 'd', k: a.device, on: a.do === 'toggle' ? 2 : a.do === 'off' ? 0 : 1 };
                if (a.do !== 'off' && Number(a.max) > 0) s.max = Number(a.max);
                steps.push(s);
            } else if (a.type === 'scene') {
                (scenes.get(a.scene)?.actions || []).forEach(x => { if (okDev(x.key)) steps.push({ t: 'd', k: x.key, on: x.on ? 1 : 0 }); });
            } else if (a.type === 'wait' && Number(a.s) > 0) {
                steps.push({ t: 'w', s: Number(a.s) });
            } else if (a.type === 'notify') {
                steps.push({ t: 'n', l: a.level || 'info', ti: a.title || r.name || '', x: a.text || '' });
            }
        });
        const days = Array.isArray(r.days) && r.days.length && r.days.length < 7 ? r.days.reduce((m, d) => m | (1 << d), 0) : 127;
        return { id: r.id, n: r.name || '', en: r.enabled === false ? 0 : 1, days, re: r.mode === 'single' ? 0 : 1, cool: Number(r.cool) || 0, tr, cd, do: steps };
    }).filter(r => r.tr.length && r.do.length);
}

/** Câu tóm tắt 1 luật: "Khi PIR phòng ngủ: Có người → bật Đèn ngủ, chờ 5 phút, tắt Đèn ngủ". */
export function ruleSummary(r, { home, sensors, scenes }) {
    const sName = id => sensors.find(s => s.id === id)?.name || '(cảm biến đã xóa)';
    const dName = key => home.devices.get(key)?.name || '(thiết bị đã xóa)';
    const dur = s => (s >= 3600 && s % 3600 === 0 ? `${s / 3600} giờ` : s >= 60 && s % 60 === 0 ? `${s / 60} phút` : `${s} giây`);
    const timeText = t => (t.kind === 'sunset' ? 'mặt trời lặn' : t.kind === 'sunrise' ? 'mặt trời mọc' : t.time) + (t.kind !== 'time' && Number(t.offset) ? ` ${t.offset > 0 ? '+' : ''}${t.offset}′` : '');
    const when = (r.when || []).map(w => {
        if (w.type === 'sensor') {
            const s = sensors.find(x => x.id === w.sensor);
            const t = typeOf(s);
            const m = valuesOf(s)[w.idx || 0];
            const cond = m?.binary ? m.binary[Number(w.v) ? 1 : 0] : `${(t.values?.[w.idx || 0]?.label || 'giá trị').toLowerCase()} ${w.op} ${w.v}${t.values?.[w.idx || 0]?.unit || ''}`;
            return `${sName(w.sensor)}: ${cond}${Number(w.for) ? ` đủ ${dur(Number(w.for))}` : ''}`;
        }
        if (w.type === 'event') return `${sName(w.sensor)} ${['được chạm', 'bấm 1 lần', 'bấm đúp', 'giữ lâu'][Number(w.ev) || 0]}`;
        if (w.type === 'device') return `${dName(w.device)} ${w.on === true ? 'vừa bật' : w.on === false ? 'vừa tắt' : 'đổi trạng thái'}`;
        if (w.type === 'time') return `lúc ${timeText(w)}`;
        return '?';
    }).join(' hoặc ');
    const then = (r.then || []).map(a => {
        if (a.type === 'device') return `${a.do === 'toggle' ? 'đảo' : a.do === 'off' ? 'tắt' : 'bật'} ${dName(a.device)}${Number(a.max) && a.do !== 'off' ? ` (tối đa ${dur(Number(a.max))})` : ''}`;
        if (a.type === 'scene') return `chạy "${scenes.get(a.scene)?.name || 'kịch bản đã xóa'}"`;
        if (a.type === 'wait') return `chờ ${dur(Number(a.s) || 0)}`;
        if (a.type === 'notify') return `báo "${a.title || r.name}"`;
        return '?';
    }).join(', ');
    return `Khi ${when || '…'}${(r.if || []).length ? ' (có điều kiện)' : ''} → ${then || '…'}`;
}

/**
 * Mẫu luật dựng sẵn: người dùng chỉ chọn 1 cảm biến + 1 thiết bị, app điền vào mọi ô còn trống.
 * Mỗi mẫu: { id, icon, label, desc, needs: { sensor: 'binary'|'value'|'press'|null, device }, make() -> luật | [luật] }.
 * Có mẫu tạo 2 luật (bật / tắt) vì PIR giữ mức cao khi người còn cử động:
 * "tắt sau X phút kể từ lúc thấy" sẽ tắt đèn khi người vẫn ở trong phòng.
 */
export const TEMPLATES = [
    { id: 'motion-light', icon: 'fa-person-walking', label: 'Có người thì bật đèn', desc: 'Thấy người: bật đèn. Không còn ai đủ 3 phút: tắt (tạo 2 luật).', needs: { sensor: 'binary', device: true },
        make: () => [
            { name: 'Có người bật đèn', when: [{ type: 'sensor', sensor: '', idx: 0, op: '==', v: 1, hys: 0, for: 0 }], if: [], then: [{ type: 'device', device: '', do: 'on' }] },
            { name: 'Hết người tắt đèn', when: [{ type: 'sensor', sensor: '', idx: 0, op: '==', v: 0, hys: 0, for: 180 }], if: [], then: [{ type: 'device', device: '', do: 'off' }] }
        ] },
    { id: 'touch-toggle', icon: 'fa-hand-pointer', label: 'Chạm / bấm nút thì đảo đèn', desc: 'Biến nút hoặc cảm biến chạm thành công tắc.', needs: { sensor: 'press', device: true },
        make: () => ({ name: 'Công tắc chạm', when: [{ type: 'event', sensor: '', ev: 1 }], if: [], then: [{ type: 'device', device: '', do: 'toggle' }] }) },
    { id: 'water', icon: 'fa-seedling', label: 'Tưới cây khi đất khô', desc: 'Đất khô hơn 30% đủ 30 giây: bơm 60 giây (tự ngắt dù có lỗi), nghỉ 30 phút.', needs: { sensor: 'value', device: true },
        make: () => ({ name: 'Tưới cây', mode: 'single', cool: 1800,
            when: [{ type: 'sensor', sensor: '', idx: 0, op: '<', v: 30, hys: 5, for: 30 }],
            if: [], then: [{ type: 'device', device: '', do: 'on', max: 90 }, { type: 'wait', s: 60 }, { type: 'device', device: '', do: 'off' }] }) },
    { id: 'door-night', icon: 'fa-door-open', label: 'Báo cửa mở ban đêm', desc: 'Cửa mở từ 23:00 tới 5:30: gửi báo động.', needs: { sensor: 'binary', device: false },
        make: () => ({ name: 'Cửa mở ban đêm', when: [{ type: 'sensor', sensor: '', idx: 0, op: '==', v: 1, hys: 0, for: 0 }],
            if: [{ type: 'window', a: { kind: 'time', time: '23:00', offset: 0 }, b: { kind: 'time', time: '05:30', offset: 0 } }],
            then: [{ type: 'notify', level: 'alarm', title: 'Cửa đang mở', text: 'Có cửa vừa mở lúc đêm' }] }) },
    { id: 'hot-fan', icon: 'fa-fan', label: 'Nóng thì bật quạt', desc: 'Trên 32°C đủ 1 phút: bật quạt. Dưới 29°C đủ 5 phút: tắt (tạo 2 luật).', needs: { sensor: 'value', device: true },
        make: () => [
            { name: 'Nóng bật quạt', when: [{ type: 'sensor', sensor: '', idx: 0, op: '>', v: 32, hys: 0, for: 60 }], if: [], then: [{ type: 'device', device: '', do: 'on' }] },
            { name: 'Mát tắt quạt', when: [{ type: 'sensor', sensor: '', idx: 0, op: '<', v: 29, hys: 0, for: 300 }], if: [], then: [{ type: 'device', device: '', do: 'off' }] }
        ] },
    { id: 'dark-light', icon: 'fa-moon', label: 'Trời tối thì bật đèn', desc: 'Ánh sáng dưới 20% đủ 1 phút: bật đèn.', needs: { sensor: 'value', device: true },
        make: () => ({ name: 'Trời tối bật đèn', when: [{ type: 'sensor', sensor: '', idx: 0, op: '<', v: 20, hys: 5, for: 60 }], if: [], then: [{ type: 'device', device: '', do: 'on' }] }) },
    { id: 'alarm', icon: 'fa-triangle-exclamation', label: 'Báo động gas / khói / rò nước', desc: 'Vượt ngưỡng: báo động lên điện thoại, Telegram, máy tính.', needs: { sensor: 'any', device: false },
        make: () => ({ name: 'Báo động', when: [{ type: 'sensor', sensor: '', idx: 0, op: '>', v: 40, hys: 5, for: 5 }], if: [],
            then: [{ type: 'notify', level: 'alarm', title: 'Báo động', text: 'Cảm biến vượt ngưỡng an toàn' }] }) },
    { id: 'blank', icon: 'fa-pen-ruler', label: 'Tự tạo từ đầu', desc: 'Tự chọn Khi / Nếu / Thì, kết hợp tùy ý.', needs: { sensor: null, device: false },
        make: () => ({ name: '', when: [{ type: 'sensor', sensor: '', idx: 0, op: '>', v: 0, hys: 0, for: 0 }], if: [], then: [{ type: 'device', device: '', do: 'on' }] }) }
];

/** Điền cảm biến / thiết bị đã chọn vào mọi ô trống của mẫu; cảm biến 2 trạng thái thì so "== 1". */
export function fillTemplate(rule, { sensor, device }) {
    const r = clone(rule);
    const fill = x => {
        if ('sensor' in x && !x.sensor && sensor) x.sensor = sensor.id;
        if ('device' in x && !x.device && device) x.device = device;
    };
    [...(r.when || []), ...(r.if || []), ...(r.then || [])].forEach(fill);
    // Mẫu "báo động" dùng với cảm biến 2 trạng thái (rò nước, mưa...): báo khi = 1
    const bi = sensor ? binaryIndex(sensor) : -1;
    if (bi >= 0) (r.when || []).forEach(w => {
        if (w.type !== 'sensor') return;
        w.idx = bi;
        if (w.op !== '==') { w.op = '=='; w.v = 1; w.hys = 0; }
    });
    if (sensor && typeOf(sensor).press) r.when = (r.when || []).map(w => (w.type === 'sensor' ? { type: 'event', sensor: sensor.id, ev: 1 } : w));
    return r;
}

export function createAuto() {
    let data = load();
    const listeners = new Set();
    const save = () => {
        try { localStorage.setItem(KEY, JSON.stringify(data)); } catch (e) { /* bỏ qua */ }
        listeners.forEach(fn => fn());
    };

    return {
        sensors: () => data.sensors,
        rules: () => data.rules,
        sensor: id => data.sensors.find(s => s.id === id) || null,
        rule: id => data.rules.find(r => r.id === id) || null,

        /** Thêm / sửa cảm biến. Ném Error(lỗi đầu tiên) nếu sai. */
        saveSensor(input, home) {
            const s = clone(input);
            const isNew = !data.sensors.some(x => x.id === s.id);
            if (isNew) {
                const base = slugify(s.name || 'cam-bien') || 'cam-bien';
                let id = base;
                for (let i = 2; data.sensors.some(x => x.id === id); i++) id = `${base}-${i}`;
                s.id = id;
            }
            const list = isNew ? [...data.sensors, s] : data.sensors.map(x => (x.id === s.id ? s : x));
            const problems = sensorProblems(s, home, list);
            if (problems.length) throw new Error(problems[0]);
            data = { ...data, sensors: list };
            save();
            return s;
        },
        removeSensor(id) {
            data = { ...data, sensors: data.sensors.filter(s => s.id !== id) };
            save();
        },

        saveRule(input) {
            const r = clone(input);
            if (!r.id) r.id = newId('r');
            if (!r.name?.trim()) throw new Error('Luật chưa có tên');
            if (!(r.when || []).length) throw new Error('Cần ít nhất 1 điều kiện "Khi"');
            if (!(r.then || []).length) throw new Error('Cần ít nhất 1 việc "Thì"');
            const exists = data.rules.some(x => x.id === r.id);
            data = { ...data, rules: exists ? data.rules.map(x => (x.id === r.id ? r : x)) : [...data.rules, r] };
            save();
            return r;
        },
        removeRule(id) {
            data = { ...data, rules: data.rules.filter(r => r.id !== id) };
            save();
        },
        setEnabled(id, enabled) {
            data = { ...data, rules: data.rules.map(r => (r.id === id ? { ...r, enabled } : r)) };
            save();
        },

        exportAll: () => clone(data),
        /** Bản nhận từ máy khác / file sao lưu. */
        importAll(next) {
            data = { sensors: Array.isArray(next?.sensors) ? next.sensors : [], rules: Array.isArray(next?.rules) ? next.rules : [] };
            save();
        },
        onChange(fn) {
            listeners.add(fn);
            return () => listeners.delete(fn);
        }
    };
}
