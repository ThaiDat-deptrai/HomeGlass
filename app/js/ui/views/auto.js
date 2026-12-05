// =============================================================
// MÀN HÌNH CẢM BIẾN & TỰ ĐỘNG (Cài đặt -> Cảm biến & tự động)
// -------------------------------------------------------------
// - Khai báo cảm biến: chọn loại, ESP, chân cắm -> ESP tự đọc (không sửa code).
// - Luật "Khi ... Nếu ... Thì ...": chọn mẫu có sẵn hoặc tự ghép tùy ý.
//   Luật chạy trên ESP trung tâm (firmware 0.5.0+): tắt app / mất mạng vẫn chạy.
// Dữ liệu: core/auto.js · danh mục cảm biến: core/sensors.js
// =============================================================

import { html, render, $ } from '../dom.js';
import { openSheet } from '../sheet.js';
import { SENSOR_TYPES, SENSOR_PINS, typeOf, valuesOf, binaryIndex, formatValue, devicePins, EVENTS } from '../../core/sensors.js';
import { OPS, TEMPLATES, ruleSummary, fillTemplate } from '../../core/auto.js';
import { CHANNEL_PINS } from '../../core/protocol.js';
import { DAYS } from '../../core/schedules.js';

const clone = x => JSON.parse(JSON.stringify(x));
const UNITS = [{ v: 1, t: 'giây' }, { v: 60, t: 'phút' }, { v: 3600, t: 'giờ' }];
const bestUnit = s => (s >= 3600 && s % 3600 === 0 ? 3600 : s >= 60 && s % 60 === 0 ? 60 : 1);
const LEVELS = { info: 'Bình thường', warn: 'Cảnh báo (có tiếng)', alarm: 'Báo động (chuông, ở lại tới khi tắt)' };

export function mount(root, ctx) {
    const { auto, store, toast } = ctx;
    const home = () => ctx.home;

    const nodeName = id => home().nodes.get(id)?.name || (id === null || id === undefined ? 'Chưa gán ESP' : `ESP ${id}`);
    const roomName = id => home().rooms.get(id)?.name || '';

    // ---------- Vẽ ----------
    function draw() {
        const sensors = auto.sensors();
        const rules = auto.rules();
        const env = { home: home(), sensors, scenes: ctx.scenes };
        render(root, html`
            <header class="page-head">
                <a class="back-link" href="#/settings"><i class="fa-solid fa-chevron-left"></i>Cài đặt</a>
                <div class="page-head__row"><h1>Cảm biến & tự động</h1></div>
                <p>Luật chạy ngay trên ESP trung tâm: tắt app hay mất Internet vẫn chạy (cần firmware 0.5.0 trở lên).</p>
            </header>

            <h2 class="section-title">Cảm biến</h2>
            <section class="card group">
                <ul class="manage-list">
                    ${sensors.map(s => {
                        const t = typeOf(s);
                        const pins = [s.pin, s.pin2].filter(Number.isInteger).map(p => `GPIO${p}`).join(' + ') || 'I2C';
                        return html`
                        <li>
                            <button class="manage-item" data-act="edit-sensor" data-id="${s.id}">
                                <span class="manage-item__icon"><i class="fa-solid ${t.icon}"></i></span>
                                <span class="manage-item__text">
                                    <strong>${s.name}</strong>
                                    <small>${t.short}${s.room ? ` · ${roomName(s.room)}` : ''} · ${nodeName(s.node)} · ${pins}</small>
                                </span>
                                <span class="sensor-val" data-sensor="${s.id}">${formatValue(s, store.sensor(s.id))}</span>
                            </button>
                            ${store.canPokeSensor && (t.binary || t.press) ? html`<button class="icon-btn" data-act="poke" data-id="${s.id}" title="Giả lập (bản demo)"><i class="fa-solid fa-hand-sparkles"></i></button>` : ''}
                        </li>`;
                    })}
                    <li><button class="manage-add" data-act="add-sensor"><i class="fa-solid fa-plus"></i>Thêm cảm biến</button></li>
                </ul>
            </section>

            <h2 class="section-title">Luật tự động</h2>
            <section class="card group">
                <ul class="manage-list">
                    ${rules.map(r => html`
                        <li class="rule-row">
                            <button class="manage-item" data-act="edit-rule" data-id="${r.id}">
                                <span class="manage-item__icon"><i class="fa-solid fa-wand-magic-sparkles"></i></span>
                                <span class="manage-item__text">
                                    <strong>${r.name}</strong>
                                    <small>${ruleSummary(r, env)}</small>
                                </span>
                            </button>
                            <button class="switch" role="switch" data-act="toggle-rule" data-id="${r.id}" aria-checked="${r.enabled !== false}" aria-label="Bật / tắt luật ${r.name}"></button>
                        </li>`)}
                    <li><button class="manage-add" data-act="add-rule"><i class="fa-solid fa-plus"></i>Thêm luật</button></li>
                </ul>
            </section>
            <p class="group__note"><i class="fa-solid fa-circle-info"></i> Mỗi ESP tối đa 8 cảm biến. Cách đấu dây từng loại: docs/tu-dong.md trên GitHub.</p>
        `);
    }

    // ---------- Cảm biến ----------
    function sensorSheet(existing) {
        const s = existing ? clone(existing) : { id: '', name: '', type: 'pir', room: null, node: [...home().nodes.keys()][0] ?? null, pin: null, pin2: null, invert: false };
        openSheet({
            title: existing ? 'Sửa cảm biến' : 'Thêm cảm biến',
            body(el) {
                const groups = {};
                Object.entries(SENSOR_TYPES).forEach(([id, t]) => (groups[t.group] ||= []).push([id, t]));
                render(el, html`
                    <label class="field"><span>Tên</span>
                        <input type="text" id="sName" maxlength="30" placeholder="Ví dụ: PIR phòng ngủ 1" value="${s.name}" />
                    </label>
                    <label class="field"><span>Loại cảm biến</span>
                        <select id="sType">${Object.entries(groups).map(([g, list]) => html`
                            <optgroup label="${g}">${list.map(([id, t]) => html`<option value="${id}" ${id === s.type ? 'selected' : ''}>${t.label}</option>`)}</optgroup>`)}
                        </select>
                    </label>
                    <div class="field-row field-row--even">
                        <label class="field"><span>Ở phòng</span>
                            <select id="sRoom"><option value="">– Không thuộc phòng –</option>
                                ${home().floors.map(f => html`<optgroup label="${f.name}">${f.rooms.map(r => html`<option value="${r.id}" ${r.id === s.room ? 'selected' : ''}>${r.name}</option>`)}</optgroup>`)}
                            </select>
                        </label>
                        <label class="field"><span>Cắm vào ESP</span>
                            <select id="sNode">${[...home().nodes.values()].map(n => html`<option value="${n.id}" ${n.id === s.node ? 'selected' : ''}>${n.name} (số ${n.id})</option>`)}</select>
                        </label>
                    </div>
                    <div class="field-row field-row--even" id="sPins"></div>
                    <p class="field__hint" id="sI2c">Cắm I2C: SDA/SCL của ESP (C3: GPIO20/21 · S3: GPIO8/9), dùng chung với mạch PCA9685.</p>
                    <label class="field" id="sNearF"><span>Báo "có người" khi vật ở gần hơn (cm)</span>
                        <input type="number" id="sNear" min="0" max="400" placeholder="Ví dụ: 50 (để trống = chỉ đo khoảng cách)" value="${s.near || ''}" />
                    </label>
                    <p class="field__hint" id="sNearHint">Đặt số này thì cảm biến dùng được như PIR ("Có người / Không có người") trong luật và mẫu "Có người thì bật đèn". Muốn bắt người ở xa hơn thì tăng số.</p>
                    <div class="row" id="sInvRow">
                        <span class="row__label row__label--wrap"><i class="fa-solid fa-right-left"></i>
                            <span>Đảo giá trị<small>Bật nếu cảm biến báo NGƯỢC (vd không có người mà hiện "có người").</small></span></span>
                        <button type="button" class="switch" role="switch" id="sInv" aria-checked="${!!s.invert}"></button>
                    </div>
                    <div class="field" id="sCal"><span>Hiệu chỉnh (số đo thô 0–4095)</span>
                        <div class="angle-row">
                            <label><small id="sCalA">Ứng với 0%</small><input type="number" id="sA" min="0" max="4095" /></label>
                            <label><small id="sCalB">Ứng với 100%</small><input type="number" id="sB" min="0" max="4095" /></label>
                        </div>
                        <p class="field__hint">Muốn xem số thô: đặt 2 ô bằng nhau (vd 0 và 0), lưu lại, ghi số đo ở 2 đầu (khô / ướt...) rồi điền vào.</p>
                    </div>
                    <p class="field__hint" id="sHint"></p>
                `);
                const paint = () => {
                    const t = SENSOR_TYPES[s.type];
                    const board = home().nodes.get(s.node)?.board || 'ESP32-C3';
                    const list = (SENSOR_PINS[board] || SENSOR_PINS['ESP32-C3'])[t.adc ? 'adc' : 'all'];
                    const usedByDev = devicePins(home(), s.node, CHANNEL_PINS);
                    const usedBySen = new Map();
                    auto.sensors().filter(x => x.node === s.node && x.id !== s.id).forEach(x => [x.pin, x.pin2].filter(Number.isInteger).forEach(p => usedBySen.set(p, x.name)));
                    const pinSelect = (field, label, optional) => {
                        const cur = s[field];
                        const opts = list.map(p => {
                            const who = usedByDev.get(p) || usedBySen.get(p);
                            return `<option value="${p}"${p === cur ? ' selected' : ''}${who ? ' disabled' : ''}>GPIO${p}${who ? ` (đang dùng: ${String(who).replace(/</g, '&lt;')})` : ''}</option>`;
                        }).join('');
                        return `<label class="field"><span>${label}</span><select data-pin="${field}"><option value="">${optional ? '– Không nối –' : '– Chọn chân –'}</option>${opts}</select></label>`;
                    };
                    let pinsHtml = t.pins.map((p, i) => pinSelect(p, t.pinNames?.[i] ? `Chân ${t.pinNames[i]}` : 'Chân tín hiệu', false)).join('');
                    if (t.xshut) pinsHtml += pinSelect('pin', 'Chân XSHUT (nếu có)', true);
                    $('#sPins', el).innerHTML = pinsHtml;
                    $('#sPins', el).hidden = !pinsHtml;
                    $('#sI2c', el).hidden = !!t.pins.length;
                    $('#sNearF', el).hidden = !t.near;
                    $('#sNearHint', el).hidden = !t.near;
                    $('#sInvRow', el).hidden = t.driver !== 'digital';
                    $('#sCal', el).hidden = !t.calib;
                    if (t.calib) {
                        $('#sA', el).value = s.a ?? t.a ?? 0;
                        $('#sB', el).value = s.b ?? t.b ?? 0;
                        $('#sCalA', el).textContent = `Ứng với 0% ${s.type === 'soil' ? '(đất khô)' : ''}`;
                        $('#sCalB', el).textContent = `Ứng với 100% ${s.type === 'soil' ? '(đất ướt)' : ''}`;
                    }
                    $('#sHint', el).textContent = t.hint || '';
                };
                paint();
                el.addEventListener('change', e => {
                    if (e.target.id === 'sType') {
                        s.type = e.target.value;
                        delete s.a; delete s.b;
                        if (!SENSOR_TYPES[s.type].pins.includes('pin2')) s.pin2 = null;
                        if (!SENSOR_TYPES[s.type].pins.length && !SENSOR_TYPES[s.type].xshut) s.pin = null;
                        paint();
                    } else if (e.target.id === 'sNode') {
                        s.node = Number(e.target.value);
                        s.pin = null; s.pin2 = null;
                        paint();
                    } else if (e.target.dataset.pin) {
                        s[e.target.dataset.pin] = e.target.value === '' ? null : Number(e.target.value);
                    }
                });
                el.addEventListener('click', e => {
                    const sw = e.target.closest('#sInv');
                    if (sw) sw.setAttribute('aria-checked', String(sw.getAttribute('aria-checked') !== 'true'));
                });
            },
            footer(el, close) {
                render(el, html`
                    ${existing ? html`<button class="btn-pill btn-danger" data-act="delete"><i class="fa-solid fa-trash"></i>Xóa</button>` : ''}
                    <span class="sheet__spacer"></span>
                    <button class="btn-pill" data-act="cancel">Hủy</button>
                    <button class="btn-pill btn-primary" data-act="save"><i class="fa-solid fa-check"></i>Lưu</button>`);
                el.addEventListener('click', e => {
                    const act = e.target.closest('button')?.dataset.act;
                    if (act === 'cancel') return close();
                    if (act === 'delete') {
                        const used = auto.rules().filter(r => JSON.stringify(r).includes(`"${existing.id}"`));
                        if (!confirm(`Xóa "${existing.name}"?${used.length ? `\n${used.length} luật đang dùng cảm biến này sẽ bỏ qua bước liên quan.` : ''}`)) return;
                        auto.removeSensor(existing.id);
                        toast('Đã xóa cảm biến', 'success');
                        close();
                        return draw();
                    }
                    if (act !== 'save') return;
                    const sheet = el.closest('.sheet');
                    s.name = $('#sName', sheet).value.trim();
                    s.room = $('#sRoom', sheet).value || null;
                    s.invert = $('#sInv', sheet).getAttribute('aria-checked') === 'true';
                    if (SENSOR_TYPES[s.type].near) s.near = Math.max(0, Math.min(400, Number($('#sNear', sheet).value) || 0));
                    else delete s.near;
                    if (SENSOR_TYPES[s.type].calib) {
                        s.a = Math.max(0, Math.min(4095, Number($('#sA', sheet).value) || 0));
                        s.b = Math.max(0, Math.min(4095, Number($('#sB', sheet).value) || 0));
                    }
                    try {
                        auto.saveSensor(s, home());
                        toast(existing ? 'Đã lưu cảm biến' : 'Đã thêm cảm biến. ESP sẽ tự đọc sau vài giây', 'success', 3500);
                        close();
                        draw();
                    } catch (err) {
                        toast(err.message, 'error', 4000);
                    }
                });
            }
        });
    }

    // ---------- Luật: chọn mẫu ----------
    function templateSheet() {
        openSheet({
            title: 'Thêm luật',
            body(el, close) {
                const sensors = auto.sensors();
                const fits = (need, s) => {
                    const t = typeOf(s);
                    if (need === 'binary') return binaryIndex(s) >= 0;
                    if (need === 'press') return !!t.press;
                    if (need === 'value') return !!t.values;
                    return !t.press;
                };
                let picked = null;
                const drawList = () => render(el, html`
                    <div class="tpl-list">
                        ${TEMPLATES.map(t => html`
                            <button class="manage-item tpl" data-tpl="${t.id}">
                                <span class="manage-item__icon"><i class="fa-solid ${t.icon}"></i></span>
                                <span class="manage-item__text"><strong>${t.label}</strong><small>${t.desc}</small></span>
                                <i class="fa-solid fa-chevron-right manage-item__go"></i>
                            </button>`)}
                    </div>`);
                const drawPick = () => {
                    const need = picked.needs;
                    const list = sensors.filter(s => fits(need.sensor, s));
                    render(el, html`
                        <p class="field__hint"><b>${picked.label}</b>: ${picked.desc}</p>
                        ${need.sensor ? html`<label class="field"><span>Cảm biến</span>
                            <select id="tSensor">${list.length ? list.map(s => html`<option value="${s.id}">${s.name}</option>`) : html`<option value="">– Chưa có cảm biến phù hợp, thêm ở mục Cảm biến –</option>`}</select></label>` : ''}
                        ${need.device ? html`<label class="field"><span>Thiết bị</span><select id="tDevice">${deviceOptions('')}</select></label>` : ''}
                        <div class="sheet__inline-actions">
                            <button class="btn-pill" data-back>Quay lại</button>
                            <button class="btn-pill btn-primary" data-go><i class="fa-solid fa-arrow-right"></i>Tiếp</button>
                        </div>`);
                };
                drawList();
                el.addEventListener('click', e => {
                    const tpl = e.target.closest('[data-tpl]');
                    if (tpl) {
                        picked = TEMPLATES.find(t => t.id === tpl.dataset.tpl);
                        if (!picked.needs.sensor && !picked.needs.device) { close(); return ruleSheet(picked.make()); }
                        return drawPick();
                    }
                    if (e.target.closest('[data-back]')) { picked = null; return drawList(); }
                    if (!e.target.closest('[data-go]')) return;
                    const sensor = picked.needs.sensor ? auto.sensor($('#tSensor', el)?.value) : null;
                    if (picked.needs.sensor && !sensor) return toast('Thêm cảm biến trước đã (mục Cảm biến)', 'error');
                    const device = picked.needs.device ? $('#tDevice', el).value : null;
                    if (picked.needs.device && !device) return toast('Chọn thiết bị', 'error');
                    const made = picked.make();
                    close();
                    if (Array.isArray(made)) {
                        made.forEach(r => auto.saveRule(fillTemplate(r, { sensor, device })));
                        toast(`Đã tạo ${made.length} luật. Bấm vào từng luật để chỉnh thêm`, 'success', 4000);
                        draw();
                    } else {
                        ruleSheet(fillTemplate(made, { sensor, device }));
                    }
                });
            }
        });
    }

    // ---------- Luật: soạn Khi / Nếu / Thì ----------
    function deviceOptions(selected) {
        return html`<option value="">– Chọn thiết bị –</option>${home().floors.flatMap(f => f.rooms.filter(r => r.devices.length).map(r => html`
            <optgroup label="${r.name}">${r.devices.map(d => html`<option value="${d.key}" ${d.key === selected ? 'selected' : ''}>${d.name}</option>`)}</optgroup>`))}`;
    }
    const sensorOptions = (selected, filter) => html`<option value="">– Chọn cảm biến –</option>${auto.sensors().filter(filter).map(s => html`<option value="${s.id}" ${s.id === selected ? 'selected' : ''}>${s.name}</option>`)}`;
    const durField = (sec, i, f, value) => {
        const u = bestUnit(Number(value) || 0);
        return html`<span class="dur"><input type="number" min="0" data-sec="${sec}" data-i="${i}" data-f="${f}" data-dur="${u}" value="${(Number(value) || 0) / u}" />
            <select data-sec="${sec}" data-i="${i}" data-durunit="${f}">${UNITS.map(x => html`<option value="${x.v}" ${x.v === u ? 'selected' : ''}>${x.t}</option>`)}</select></span>`;
    };
    const timeFields = (sec, i, prefix, t) => html`
        <select data-sec="${sec}" data-i="${i}" data-f="${prefix}kind" data-redraw>
            <option value="time" ${t.kind === 'time' ? 'selected' : ''}>Giờ</option>
            <option value="sunset" ${t.kind === 'sunset' ? 'selected' : ''}>Mặt trời lặn</option>
            <option value="sunrise" ${t.kind === 'sunrise' ? 'selected' : ''}>Mặt trời mọc</option>
        </select>
        ${t.kind === 'time' || !t.kind
            ? html`<input type="time" data-sec="${sec}" data-i="${i}" data-f="${prefix}time" value="${t.time || '18:00'}" />`
            : html`<span class="dur"><input type="number" data-sec="${sec}" data-i="${i}" data-f="${prefix}offset" data-num value="${t.offset || 0}" /><small>phút (±)</small></span>`}`;

    /** Ô so sánh: cảm biến 2 trạng thái -> chọn trạng thái; còn lại -> phép so + số. */
    function compareFields(sec, i, item) {
        const s = auto.sensor(item.sensor);
        const vals = valuesOf(s);
        const m = vals[item.idx || 0];
        return html`
            ${vals.length > 1 ? html`<select data-sec="${sec}" data-i="${i}" data-f="idx" data-num data-redraw>${vals.map((v, k) => html`<option value="${k}" ${k === (item.idx || 0) ? 'selected' : ''}>${v.label}</option>`)}</select>` : ''}
            ${m?.binary
                ? html`<select data-sec="${sec}" data-i="${i}" data-f="v" data-num data-binary>${[1, 0].map(v => html`<option value="${v}" ${Number(item.v) === v ? 'selected' : ''}>${m.binary[v]}</option>`)}</select>`
                : html`<select data-sec="${sec}" data-i="${i}" data-f="op">${Object.entries(OPS).map(([op, t]) => html`<option value="${op}" ${op === (item.op || '>') ? 'selected' : ''}>${t}</option>`)}</select>
                       <span class="dur"><input type="number" step="any" data-sec="${sec}" data-i="${i}" data-f="v" data-num value="${item.v ?? 0}" /><small>${m?.unit || ''}</small></span>`}`;
    }

    function rowHtml(sec, item, i, r) {
        const kinds = sec === 'when'
            ? { sensor: 'Cảm biến', event: 'Nút / chạm', device: 'Thiết bị', time: 'Đến giờ' }
            : sec === 'if' ? { sensor: 'Cảm biến', device: 'Thiết bị', window: 'Khung giờ' }
            : { device: 'Thiết bị', scene: 'Kịch bản', wait: 'Chờ', notify: 'Thông báo' };
        const head = html`<select class="rule-kind" data-sec="${sec}" data-i="${i}" data-kind>${Object.entries(kinds).map(([k, t]) => html`<option value="${k}" ${k === item.type ? 'selected' : ''}>${t}</option>`)}</select>`;
        let body = '';
        if (item.type === 'sensor') {
            body = html`
                <select data-sec="${sec}" data-i="${i}" data-f="sensor" data-redraw>${sensorOptions(item.sensor, s => !typeOf(s).press)}</select>
                ${item.sensor ? compareFields(sec, i, item) : ''}
                ${sec === 'when' ? html`<label class="rule-sub"><small>giữ đủ</small>${durField(sec, i, 'for', item.for)}</label>` : ''}
                ${sec === 'when' && !valuesOf(auto.sensor(item.sensor))[item.idx || 0]?.binary && item.sensor ? html`<label class="rule-sub"><small>độ trễ chống bật tắt liên tục</small><input type="number" step="any" min="0" data-sec="${sec}" data-i="${i}" data-f="hys" data-num value="${item.hys || 0}" /></label>` : ''}`;
        } else if (item.type === 'event') {
            body = html`
                <select data-sec="${sec}" data-i="${i}" data-f="sensor">${sensorOptions(item.sensor, s => typeOf(s).press)}</select>
                <select data-sec="${sec}" data-i="${i}" data-f="ev" data-num>${[1, 2, 3, 0].map(v => html`<option value="${v}" ${Number(item.ev) === v ? 'selected' : ''}>${EVENTS[v]}</option>`)}</select>`;
        } else if (item.type === 'device' && sec !== 'then') {
            const states = sec === 'when' ? [['true', 'vừa bật'], ['false', 'vừa tắt'], ['null', 'đổi trạng thái']] : [['true', 'đang bật'], ['false', 'đang tắt']];
            body = html`
                <select data-sec="${sec}" data-i="${i}" data-f="device">${deviceOptions(item.device)}</select>
                <select data-sec="${sec}" data-i="${i}" data-f="on" data-tri>${states.map(([v, t]) => html`<option value="${v}" ${String(item.on ?? null) === v ? 'selected' : ''}>${t}</option>`)}</select>`;
        } else if (item.type === 'time') {
            body = timeFields(sec, i, '', item);
        } else if (item.type === 'window') {
            body = html`<span class="rule-sub"><small>từ</small>${timeFields(sec, i, 'a.', item.a || {})}</span><span class="rule-sub"><small>tới</small>${timeFields(sec, i, 'b.', item.b || {})}</span>`;
        } else if (item.type === 'device') {
            body = html`
                <select data-sec="${sec}" data-i="${i}" data-f="do" data-redraw>${[['on', 'Bật'], ['off', 'Tắt'], ['toggle', 'Đảo (bật ↔ tắt)']].map(([v, t]) => html`<option value="${v}" ${v === (item.do || 'on') ? 'selected' : ''}>${t}</option>`)}</select>
                <select data-sec="${sec}" data-i="${i}" data-f="device">${deviceOptions(item.device)}</select>
                ${item.do !== 'off' ? html`<label class="rule-sub"><small>tự tắt sau (an toàn, 0 = không)</small>${durField(sec, i, 'max', item.max)}</label>` : ''}`;
        } else if (item.type === 'scene') {
            body = html`<select data-sec="${sec}" data-i="${i}" data-f="scene"><option value="">– Chọn kịch bản –</option>${ctx.scenes.list().map(sc => html`<option value="${sc.id}" ${sc.id === item.scene ? 'selected' : ''}>${sc.name}</option>`)}</select>`;
        } else if (item.type === 'wait') {
            body = durField(sec, i, 's', item.s);
        } else if (item.type === 'notify') {
            body = html`
                <select data-sec="${sec}" data-i="${i}" data-f="level">${Object.entries(LEVELS).map(([v, t]) => html`<option value="${v}" ${v === (item.level || 'info') ? 'selected' : ''}>${t}</option>`)}</select>
                <input type="text" maxlength="40" placeholder="Tiêu đề (để trống = tên luật)" data-sec="${sec}" data-i="${i}" data-f="title" value="${item.title || ''}" />
                <input type="text" maxlength="120" placeholder="Nội dung" data-sec="${sec}" data-i="${i}" data-f="text" value="${item.text || ''}" />`;
        }
        return html`
            <div class="rule-item">
                <div class="rule-item__head">${head}<button type="button" class="icon-btn" data-rm="${sec}" data-i="${i}" aria-label="Bỏ dòng này"><i class="fa-solid fa-xmark"></i></button></div>
                <div class="rule-item__body">${body}</div>
            </div>`;
    }

    const BLANK = {
        sensor: () => ({ type: 'sensor', sensor: '', idx: 0, op: '>', v: 0, hys: 0, for: 0 }),
        event: () => ({ type: 'event', sensor: '', ev: 1 }),
        device: sec => (sec === 'then' ? { type: 'device', device: '', do: 'on' } : { type: 'device', device: '', on: true }),
        time: () => ({ type: 'time', kind: 'time', time: '18:00', offset: 0 }),
        window: () => ({ type: 'window', a: { kind: 'time', time: '22:00', offset: 0 }, b: { kind: 'time', time: '06:00', offset: 0 } }),
        scene: () => ({ type: 'scene', scene: '' }),
        wait: () => ({ type: 'wait', s: 60 }),
        notify: () => ({ type: 'notify', level: 'info', title: '', text: '' })
    };

    function ruleSheet(input) {
        const r = { enabled: true, mode: 'restart', cool: 0, days: [], when: [], if: [], then: [], ...clone(input) };
        const existing = !!(r.id && auto.rule(r.id));
        openSheet({
            title: existing ? 'Sửa luật' : 'Luật mới',
            body(el) {
                const redraw = () => {
                    render(el, html`
                        <label class="field"><span>Tên luật</span>
                            <input type="text" id="rName" maxlength="40" placeholder="Ví dụ: Tưới cây buổi sáng" value="${r.name || ''}" />
                        </label>
                        ${[['when', 'KHI', '1 trong các điều sau xảy ra'], ['if', 'NẾU', 'tất cả đều đúng (bỏ trống = luôn đúng)'], ['then', 'THÌ', 'làm lần lượt từ trên xuống']].map(([sec, title, note]) => html`
                            <div class="rule-sec">
                                <h3><b>${title}</b> <small>${note}</small></h3>
                                ${r[sec].map((item, i) => rowHtml(sec, item, i, r))}
                                <button type="button" class="manage-add" data-add="${sec}"><i class="fa-solid fa-plus"></i>Thêm</button>
                            </div>`)}
                        <div class="field"><span>Chạy vào các ngày (không chọn = mọi ngày)</span>
                            <div class="day-pick" id="rDays">${DAYS.map(d => html`<button type="button" data-day="${d.v}" aria-pressed="${(r.days || []).includes(d.v)}">${d.t}</button>`)}</div>
                        </div>
                        <div class="field"><span>Khi điều kiện lại xảy ra lúc luật đang chạy dở (đang "chờ")</span>
                            <select id="rMode">
                                <option value="restart" ${r.mode !== 'single' ? 'selected' : ''}>Chạy lại từ đầu (đếm lại thời gian chờ)</option>
                                <option value="single" ${r.mode === 'single' ? 'selected' : ''}>Bỏ qua, để lần đang chạy làm xong</option>
                            </select>
                        </div>
                        <label class="field"><span>Nghỉ giữa 2 lần chạy</span>${durField('opt', 0, 'cool', r.cool)}</label>
                        <div class="row">
                            <span class="row__label"><i class="fa-solid fa-power-off"></i>Bật luật này</span>
                            <button type="button" class="switch" role="switch" id="rOn" aria-checked="${r.enabled !== false}"></button>
                        </div>
                    `);
                };
                redraw();

                const target = (sec, i) => (sec === 'opt' ? r : r[sec][i]);
                const setField = (obj, f, value) => {
                    if (f.includes('.')) {
                        const [a, b] = f.split('.');
                        obj[a] = { ...(obj[a] || {}), [b]: value };
                    } else obj[f] = value;
                };
                const onEdit = e => {
                    const t = e.target;
                    if (t.id === 'rName') { r.name = t.value; return; }
                    if (t.id === 'rMode') { r.mode = t.value; return; }
                    const sec = t.dataset.sec;
                    if (!sec) return;
                    const i = Number(t.dataset.i);
                    if (t.dataset.kind !== undefined) {
                        r[sec][i] = BLANK[t.value](sec);
                        return redraw();
                    }
                    const obj = target(sec, i);
                    if (t.dataset.durunit) {
                        const input = t.parentElement.querySelector('input');
                        obj[t.dataset.durunit] = Math.round((Number(input.value) || 0) * Number(t.value));
                        input.dataset.dur = t.value;
                        return;
                    }
                    const f = t.dataset.f;
                    let value = t.value;
                    if (t.dataset.dur) value = Math.round((Number(value) || 0) * Number(t.dataset.dur));
                    else if (t.dataset.num !== undefined) value = Number(value) || 0;
                    else if (t.dataset.tri !== undefined) value = value === 'null' ? null : value === 'true';
                    setField(obj, f, value);
                    if (t.dataset.binary !== undefined) { obj.op = '=='; obj.hys = 0; }
                    if (f === 'sensor') {
                        const s = auto.sensor(value);
                        const bi = binaryIndex(s);
                        obj.idx = Math.max(0, bi);
                        if (bi >= 0) { obj.op = '=='; obj.v = 1; obj.hys = 0; }
                    }
                    if (t.dataset.redraw !== undefined && e.type === 'change') redraw();
                };
                el.addEventListener('input', onEdit);
                el.addEventListener('change', onEdit);
                el.addEventListener('click', e => {
                    const add = e.target.closest('[data-add]');
                    if (add) {
                        const sec = add.dataset.add;
                        const first = sec === 'then' ? 'device' : sec === 'if' ? 'window' : 'sensor';
                        r[sec].push(BLANK[first](sec));
                        return redraw();
                    }
                    const rm = e.target.closest('[data-rm]');
                    if (rm) {
                        r[rm.dataset.rm].splice(Number(rm.dataset.i), 1);
                        return redraw();
                    }
                    const day = e.target.closest('[data-day]');
                    if (day) {
                        const v = Number(day.dataset.day);
                        r.days = (r.days || []).includes(v) ? r.days.filter(x => x !== v) : [...(r.days || []), v];
                        day.setAttribute('aria-pressed', String(r.days.includes(v)));
                        return;
                    }
                    const on = e.target.closest('#rOn');
                    if (on) {
                        r.enabled = on.getAttribute('aria-checked') !== 'true';
                        on.setAttribute('aria-checked', String(r.enabled));
                    }
                });
            },
            footer(el, close) {
                render(el, html`
                    ${existing ? html`<button class="btn-pill btn-danger" data-act="delete"><i class="fa-solid fa-trash"></i>Xóa</button>` : ''}
                    <button class="btn-pill" data-act="test" title="Làm các bước THÌ ngay bây giờ (bỏ qua KHI / NẾU)"><i class="fa-solid fa-play"></i>Chạy thử</button>
                    <span class="sheet__spacer"></span>
                    <button class="btn-pill" data-act="cancel">Hủy</button>
                    <button class="btn-pill btn-primary" data-act="save"><i class="fa-solid fa-check"></i>Lưu</button>`);
                el.addEventListener('click', e => {
                    const act = e.target.closest('button')?.dataset.act;
                    if (act === 'cancel') return close();
                    if (act === 'test') return runNow(r);
                    if (act === 'delete') {
                        if (!confirm(`Xóa luật "${r.name}"?`)) return;
                        auto.removeRule(r.id);
                        toast('Đã xóa luật', 'success');
                        close();
                        return draw();
                    }
                    if (act !== 'save') return;
                    const missing = [...r.when, ...r.if, ...r.then].find(x =>
                        (['sensor', 'event'].includes(x.type) && !x.sensor) || (x.type === 'device' && !x.device) || (x.type === 'scene' && !x.scene));
                    if (missing) return toast('Còn ô chưa chọn cảm biến / thiết bị / kịch bản', 'error');
                    try {
                        auto.saveRule(r);
                        toast(store.transportName === 'demo' ? 'Đã lưu luật (bản demo: luật chạy trên ESP thật, ở đây chỉ "Chạy thử" được)' : 'Đã lưu. ESP trung tâm nhận luật sau vài giây', 'success', 4000);
                        close();
                        draw();
                    } catch (err) {
                        toast(err.message, 'error');
                    }
                });
            }
        });
    }

    /** Chạy thử các bước THÌ ngay trên app (gửi lệnh như bấm tay). */
    function runNow(r) {
        const steps = [...r.then];
        const next = () => {
            const a = steps.shift();
            if (!a) return toast('Chạy thử xong', 'success');
            if (a.type === 'device' && a.device) {
                const on = a.do === 'toggle' ? !store.get(a.device)?.on : a.do !== 'off';
                store.set(a.device, on);
            } else if (a.type === 'scene') {
                store.setMany(ctx.scenes.get(a.scene)?.actions || []);
            } else if (a.type === 'notify') {
                toast(`🔔 ${a.title || r.name}${a.text ? `: ${a.text}` : ''}`, a.level === 'info' ? 'info' : 'error', 4000);
            } else if (a.type === 'wait') {
                const s = Math.min(Number(a.s) || 0, 15);
                toast(`Chờ ${a.s} giây${a.s > 15 ? ' (chạy thử: rút còn 15 giây)' : ''}…`, 'info', 2000);
                return setTimeout(next, s * 1000);
            }
            next();
        };
        next();
    }

    // ---------- Sự kiện ----------
    root.addEventListener('click', e => {
        const btn = e.target.closest('[data-act]');
        if (!btn) return;
        const id = btn.dataset.id;
        switch (btn.dataset.act) {
            case 'add-sensor': return sensorSheet(null);
            case 'edit-sensor': return sensorSheet(auto.sensor(id));
            case 'poke': return store.pokeSensor(id);
            case 'add-rule': return templateSheet();
            case 'edit-rule': return ruleSheet(auto.rule(id));
            case 'toggle-rule': {
                const on = btn.getAttribute('aria-checked') !== 'true';
                btn.setAttribute('aria-checked', String(on));
                auto.setEnabled(id, on);
                return toast(on ? 'Đã bật luật' : 'Đã tắt luật', 'info');
            }
        }
    });

    // Giá trị cảm biến đổi: chỉ sửa đúng ô chữ (không vẽ lại cả trang)
    const offStore = store.subscribe(ev => {
        if (ev.type === 'sensor') {
            const el = root.querySelector(`.sensor-val[data-sensor="${CSS.escape(ev.key)}"]`);
            if (el) el.textContent = formatValue(auto.sensor(ev.key), store.sensor(ev.key));
        }
        if (ev.type === 'sensorEvent') {
            const el = root.querySelector(`.sensor-val[data-sensor="${CSS.escape(ev.key)}"]`);
            if (!el) return;
            el.textContent = `${EVENTS[ev.ev] || 'bấm'}!`;
            el.classList.remove('is-flash');
            void el.offsetWidth;
            el.classList.add('is-flash');
            setTimeout(() => { if (el.isConnected) el.textContent = formatValue(auto.sensor(ev.key), store.sensor(ev.key)); }, 1500);
        }
    });
    const offAuto = auto.onChange(() => { if (!document.querySelector('.sheet-overlay.show')) draw(); });

    draw();
    return () => { offStore(); offAuto(); };
}
