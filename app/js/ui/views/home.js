// =============================================================
// MÀN HÌNH NHÀ - tổng quan, kịch bản nhanh, tầng -> phòng -> thiết bị
// -------------------------------------------------------------
// Các tầng nằm cạnh nhau như trang sách: vuốt ngang hoặc bấm
// "Tất cả | Tầng 1 | Tầng 2" để lật. Trên máy tính, phòng xếp thành thẻ nhiều cột.
// Mục "Tất cả": các nút hay bật tắt nhất + mỗi phòng 1 thẻ gọn.
// =============================================================

import { html, render, $, $$ } from '../dom.js';
import { deviceIcon, roomIcon } from '../icons.js';
import { tap } from '../feedback.js';
import { pop, rollNumber, reducedMotion, riseIn, stretch, bloom, EASE_SPRING_SOFT } from '../motion.js';
import { onSwipe, decide, rubber, decideStep, dragFollow, isPhone, EDGE_BACK } from '../swipe.js';
import { isLight } from '../../core/config.js';
import { mountStairs } from './stairs.js';

const FLOOR_KEY = 'hg.ui.floorTab'; // số thứ tự mục đang xem (0 = "Tất cả")
const PAGE_GAP = 32; // khớp với .pager__track { gap }

// ---------- Mục "Tất cả": nút hay bật tắt nhất (đếm số lần bấm, lưu trên máy này) ----------
const USAGE_KEY = 'hg.ui.usage';
const FAV_COUNT = 6;

function loadUsage() {
    try { return JSON.parse(localStorage.getItem(USAGE_KEY)) || {}; } catch { return {}; }
}

function countUse(key) {
    const usage = loadUsage();
    usage[key] = (usage[key] || 0) + 1;
    try { localStorage.setItem(USAGE_KEY, JSON.stringify(usage)); } catch { /* chế độ ẩn danh: bỏ qua */ }
}

/** Bấm nhiều nhất lên đầu; bằng nhau (hoặc chưa bấm lần nào) thì theo thứ tự trong nhà. */
function favorites(devices) {
    const usage = loadUsage();
    return devices
        .map((d, i) => ({ d, i, n: usage[d.key] || 0 }))
        .sort((a, b) => b.n - a.n || a.i - b.i)
        .slice(0, FAV_COUNT)
        .map(x => x.d);
}

const STATUS_TEXT = {
    demo: 'Bản demo',
    connecting: 'Đang kết nối…',
    online: 'Đã kết nối',
    offline: 'Mất kết nối'
};

function greeting() {
    const h = new Date().getHours();
    if (h < 11) return 'Chào buổi sáng';
    if (h < 14) return 'Chào buổi trưa';
    if (h < 18) return 'Chào buổi chiều';
    return 'Chào buổi tối';
}

function dateText() {
    const text = new Date().toLocaleDateString('vi-VN', { weekday: 'long', day: 'numeric', month: 'long' });
    return text.charAt(0).toUpperCase() + text.slice(1);
}

function statusLabel(state) {
    if (state.pending) return 'Đang gửi…';
    if (state.on === null) return 'Chưa rõ';
    return state.on ? 'Đang bật' : 'Đang tắt';
}

const clamp = (n, lo, hi) => Math.max(lo, Math.min(hi, n));

function roomHtml(room) {
    return html`
        <section class="room" data-room="${room.id}">
            <header class="room__head">
                <span class="room__icon"><i class="fa-solid ${roomIcon(room)}"></i></span>
                <div class="room__title">
                    <h2>${room.name}</h2>
                    <span class="room__meta"></span>
                </div>
                ${room.devices.length ? html`<button class="btn-pill room__all"></button>` : ''}
            </header>
            ${room.devices.length
                ? html`<div class="tiles">${room.devices.map(d => tileHtml(d))}</div>`
                : html`<a class="room__empty" href="#/manage"><i class="fa-solid fa-plus"></i>Thêm thiết bị cho phòng này</a>`}
        </section>`;
}

function tileHtml(d, mini = false) {
    return html`
        <button class="tile ${mini ? 'tile--mini' : ''}" data-key="${d.key}" data-type="${d.type}">
            <span class="tile__icon"><i class="fa-solid ${deviceIcon(d)}"></i></span>
            <span class="tile__name">${d.name}</span>
            <span class="tile__status"></span>
        </button>`;
}

/** Trang "Tất cả": nút hay dùng ở trên, bên dưới mỗi phòng 1 thẻ gọn với nút nhỏ. */
function allPageHtml(home) {
    const rooms = [...home.rooms.values()].filter(r => r.devices.length);
    if (!rooms.length) return html`<div class="card empty"><i class="fa-solid fa-lightbulb"></i>Nhà chưa có thiết bị nào.<br><a href="#/manage">Thêm thiết bị</a></div>`;
    return html`
        <section class="favs">
            <h2 class="section-title">Hay dùng</h2>
            <div class="tiles">${favorites(home.allDevices).map(d => tileHtml(d))}</div>
        </section>
        <h2 class="section-title">Từng phòng</h2>
        <div class="mini-rooms">
            ${rooms.map(r => html`
                <section class="room room--mini" data-room="${r.id}">
                    <header class="room__head">
                        <span class="room__icon"><i class="fa-solid ${roomIcon(r)}"></i></span>
                        <div class="room__title">
                            <h2>${r.name}</h2>
                            <span class="room__meta" data-floor="${r.floor.name}"></span>
                        </div>
                        <button class="btn-pill room__all"></button>
                    </header>
                    <div class="minis">${r.devices.map(d => tileHtml(d, true))}</div>
                </section>`)}
        </div>`;
}

/** Nội dung 1 trang: tầng thường -> danh sách phòng; khu cầu thang -> bảng điều khiển riêng. */
function pageHtml(floor) {
    // Nhà có thể có nhiều cầu thang (vd 2 cầu thang song song): mỗi cái 1 bảng điều khiển
    const stairs = floor.type === 'stairs' ? floor.rooms.flatMap(r => r.devices).filter(d => d.type === 'stairs') : [];
    if (stairs.length) return html`<div class="stairs-list">${stairs.map(s => html`<div class="stairs-host" data-key="${s.key}"></div>`)}</div>`;
    if (floor.rooms.length) return html`<div class="rooms">${floor.rooms.map(roomHtml)}</div>`;
    return html`<div class="card empty"><i class="fa-solid fa-couch"></i>${floor.name} chưa có phòng nào.<br><a href="#/manage">Thêm phòng</a></div>`;
}

export function mount(root, ctx) {
    const { home, store, scenes, settings, toast } = ctx;
    const lights = home.allDevices.filter(isLight);
    const others = home.allDevices.filter(d => !isLight(d));
    const floors = home.floors;
    // Mục 0 = "Tất cả", sau đó là từng tầng
    const tabs = ['Tất cả', ...floors.map(f => f.name)];
    let floorIndex = clamp(Number(sessionStorage.getItem(FLOOR_KEY)) || 0, 0, tabs.length - 1);

    render(root, html`
        <header class="home-head">
            <div>
                <p class="home-head__date">${dateText()}</p>
                <h1>${greeting()}</h1>
            </div>
            <div class="status" id="status"><span class="status__dot"></span><span id="statusText"></span></div>
        </header>

        <div class="home-top">
            <section class="hero card" id="hero">
                <div class="hero__glow"></div>
                <div class="hero__count"><span id="heroCount">0</span></div>
                <div class="hero__text">
                    <div class="hero__label" id="heroLabel"></div>
                    <div class="hero__sub" id="heroSub"></div>
                </div>
                <button class="btn-pill" id="allOff"><i class="fa-solid fa-power-off"></i>Tắt tất cả</button>
            </section>

            <section class="quick">
                <h2 class="section-title quick__title">Kịch bản nhanh</h2>
                <div class="chips" id="sceneChips"></div>
            </section>
        </div>

        <div class="floor-bar">
            <div class="segmented segmented--block" id="floors" role="tablist" style="--n:${tabs.length}; --i:${floorIndex}">
                <span class="segmented__thumb"></span>
                ${tabs.map((name, i) => html`<button role="tab" data-index="${i}">${name}</button>`)}
            </div>
        </div>

        <div class="pager" id="pager">
            <div class="pager__track" id="track">
                <div class="pager__page" data-index="0" role="tabpanel" aria-label="Tất cả">${allPageHtml(home)}</div>
                ${floors.map((f, i) => html`
                    <div class="pager__page" data-index="${i + 1}" role="tabpanel" aria-label="${f.name}">${pageHtml(f)}</div>`)}
            </div>
        </div>
    `);

    // Gắn bảng điều khiển cầu thang vào trang của nó
    const stairsCleanups = $$('.stairs-host', root).map(host => mountStairs(host, ctx, home.devices.get(host.dataset.key)));

    const pager = $('#pager', root);
    const track = $('#track', root);
    const pages = $$('.pager__page', root);
    const seg = $('#floors', root);
    const lastOn = new Map(); // để biết thiết bị nào vừa ĐỔI trạng thái (cho hiệu ứng nảy)

    // ---------- Vẽ ----------
    function drawStatus() {
        const status = store.status();
        $('#status', root).dataset.state = status;
        $('#statusText', root).textContent = STATUS_TEXT[status] || status;
    }

    function drawHero() {
        const n = store.countOn(lights);
        const extra = store.countOn(others);
        $('#hero', root).classList.toggle('is-lit', n > 0);
        rollNumber($('#heroCount', root), n);
        $('#heroLabel', root).textContent = n > 0 ? 'đèn đang bật' : 'Tất cả đèn đã tắt';
        const perFloor = floors.map(f => `${f.name}: ${store.countOn(lights.filter(d => d.floor === f))}`).join('  ·  ');
        $('#heroSub', root).textContent = extra ? `${perFloor}  ·  +${extra} thiết bị khác` : perFloor;
        $('#allOff', root).disabled = n + extra === 0;
    }

    /** Kịch bản đang chạy thì chip "sáng" lên như đèn bật. */
    function drawChips() {
        const active = scenes.activeId();
        render($('#sceneChips', root), html`${scenes.list().map(s => html`
            <button class="chip ${s.id === active ? 'is-active' : ''}" data-scene="${s.id}" aria-pressed="${s.id === active}">
                <i class="fa-solid ${s.icon}"></i>${s.name}
            </button>`)}`);
    }

    /** 1 thiết bị có thể hiện ở nhiều chỗ (trang tầng + trang "Tất cả"): vẽ hết. */
    function drawTile(key) {
        const tiles = $$(`.tile[data-key="${CSS.escape(key)}"]`, track);
        const state = store.get(key);
        const changed = lastOn.has(key) && lastOn.get(key) !== state.on && state.on !== null;
        tiles.forEach(tile => {
            tile.classList.toggle('is-on', state.on === true);
            tile.classList.toggle('is-pending', state.pending);
            tile.classList.toggle('is-unknown', state.on === null && !state.pending);
            tile.setAttribute('aria-pressed', String(state.on === true));
            tile.querySelector('.tile__status').textContent = statusLabel(state);
            if (changed) {
                pop(tile.querySelector('.tile__icon'));
                if (state.on) bloom(tile);
            }
        });
        lastOn.set(key, state.on);
    }

    function drawRoomMeta(room) {
        const n = store.countOn(room.devices);
        const text = !room.devices.length
            ? 'Chưa có thiết bị'
            : n ? `${n}/${room.devices.length} đang bật` : 'Đang tắt';
        $$(`.room[data-room="${CSS.escape(room.id)}"]`, track).forEach(el => {
            const meta = el.querySelector('.room__meta');
            // Thẻ gọn ở trang "Tất cả" ghi thêm tên tầng
            meta.textContent = meta.dataset.floor ? `${meta.dataset.floor} · ${text}` : text;
            const allBtn = el.querySelector('.room__all');
            if (allBtn) allBtn.textContent = n ? 'Tắt hết' : 'Bật hết';
        });
    }

    // ---------- Lật trang tầng ----------
    // Trong lúc trượt: cả trang cũ và trang mới đều hiện (is-peek), tắt kính mờ (is-moving).
    // Trượt xong ("settle"): ẩn trang cũ, bật lại kính mờ.
    const pageWidth = () => (pages[0]?.getBoundingClientRect().width || pager.clientWidth) + PAGE_GAP;
    let settleTimer = 0;

    function settle() {
        clearTimeout(settleTimer);
        pager.classList.remove('is-moving');
        pages.forEach(p => p.classList.remove('is-peek'));
    }

    function placeTrack(dx = 0, animate = false) {
        if (animate && !reducedMotion()) {
            pager.classList.add('is-moving');
            // Điện thoại: lò xo mềm (hơi nảy ở cuối) như iPhone; máy tính giữ như cũ
            track.style.transition = isPhone() ? `transform 0.6s ${EASE_SPRING_SOFT}` : 'transform 0.5s var(--ease-ios)';
            clearTimeout(settleTimer);
            settleTimer = setTimeout(settle, 620);
        } else {
            track.style.transition = 'none';
        }
        // Tính theo % bề ngang của chính nó, KHÔNG theo số px đo lúc trước: thanh cuộn hiện/ẩn
        // (trang dài ra) làm bề ngang đổi mà không có sự kiện resize -> trang thứ 3 bị lệch.
        track.style.transform = `translateX(calc(${-floorIndex * 100}% - ${floorIndex * PAGE_GAP}px + ${dx}px))`;
    }

    function drawFloorTabs(progress = floorIndex) {
        seg.style.setProperty('--i', clamp(progress, 0, tabs.length - 1));
        $$('button', seg).forEach((b, i) => b.setAttribute('aria-selected', String(i === floorIndex)));
    }

    function showFloor(index, animate = true) {
        const previous = floorIndex;
        floorIndex = index;
        sessionStorage.setItem(FLOOR_KEY, String(index));
        pages.forEach((p, i) => {
            p.classList.toggle('is-active', i === index);
            // Trang cũ (và trang vừa ló ra khi kéo) vẫn hiện trong lúc trượt,
            // để không bị "biến mất" giữa chừng. settle() sẽ ẩn sau khi trượt xong.
            if (animate && i === previous && i !== index) p.classList.add('is-peek');
            p.toggleAttribute('inert', i !== index);
        });
        placeTrack(0, animate);
        if (!animate) settle();
        drawFloorTabs();
    }

    /** Đổi tầng có hiệu ứng (điện thoại: viên chọn giãn ra, phòng nổi lên lần lượt). */
    function goFloor(index) {
        const dir = Math.sign(index - floorIndex);
        if (!dir) return;
        showFloor(index);
        stretch($('.segmented__thumb', seg), dir);
        riseIn($$('.favs, .room, .stairs, .card', pages[index]), { from: 90 });
    }

    // ---------- ĐIỆN THOẠI: vuốt ở BẤT KỲ đâu trên màn hình Nhà = đổi đúng 1 tầng ----------
    // Kéo thì trang chỉ nhích theo tay (nặng dần, không lộ trang bên cạnh); thả tay mới đổi.
    // Ở tầng đầu / cuối: nảy lại, KHÔNG nhảy sang tab khác (đổi tab bằng thanh dưới).
    let dragPage = null;

    function finishDrag(step) {
        const page = dragPage;
        dragPage = null;
        if (!page) return;
        const from = page.style.transform;
        const fromOpacity = Number(page.style.opacity || 1);
        const d = parseFloat((from.match(/-?[\d.]+/) || [0])[0]) || 0;
        page.style.transform = '';
        page.style.opacity = '';
        const target = floorIndex + step;
        if (step && target >= 0 && target < tabs.length) {
            tap(settings);
            placeTrack(d);       // nối tiếp đúng chỗ ngón tay đang để...
            void track.offsetWidth;
            goFloor(target);      // ...rồi lò xo sang tầng mới
            page.animate([{ opacity: fromOpacity }, { opacity: 1 }], { duration: 300 });
            return;
        }
        pager.classList.remove('is-moving');
        if (from && !reducedMotion()) {
            page.animate([{ transform: from, opacity: fromOpacity }, { transform: 'none', opacity: 1 }], { duration: 520, easing: EASE_SPRING_SOFT });
        }
    }

    onSwipe(root, {
        start(dx, x0) {
            if (!isPhone() || tabs.length < 2 || x0 < EDGE_BACK) return false;
            settle();
            dragPage = pages[floorIndex];
            pager.classList.add('is-moving');
            return true;
        },
        move(dx) {
            if (!dragPage) return;
            const w = pager.clientWidth || window.innerWidth;
            const target = floorIndex + (dx < 0 ? 1 : -1);
            const ok = target >= 0 && target < tabs.length;
            const d = ok ? dragFollow(dx, w) : rubber(dx, w) * 0.22;
            dragPage.style.transform = `translateX(${d}px)`;
            dragPage.style.opacity = String(1 - Math.min(Math.abs(d) / w, 1) * 0.4);
        },
        end(dx, velocity) { finishDrag(decideStep(dx, velocity)); },
        cancel() { finishDrag(0); }
    });

    // ---------- MÁY TÍNH (màn hình cảm ứng to): trang bám ngón tay như cũ ----------
    onSwipe(pager, {
        start(dx) {
            if (isPhone()) return false; // điện thoại: để bộ vuốt ở trên lo
            const target = floorIndex + (dx < 0 ? 1 : -1);
            if (target < 0 || target >= tabs.length) return false; // ở mép: nhường cho vuốt đổi tab
            clearTimeout(settleTimer);
            pages[target].classList.add('is-peek');
            pager.classList.add('is-moving');
            seg.classList.add('is-dragging');
            return true;
        },
        move(dx) {
            const w = pageWidth();
            const target = floorIndex + (dx < 0 ? 1 : -1);
            const ok = target >= 0 && target < tabs.length;
            if (ok) pages[target].classList.add('is-peek');
            const x = ok ? dx : rubber(dx, w) * 0.4;
            placeTrack(x);
            drawFloorTabs(floorIndex - x / w);
        },
        end(dx, velocity) {
            seg.classList.remove('is-dragging');
            const step = decide(dx, velocity, pageWidth());
            const target = floorIndex + step;
            if (step && target >= 0 && target < tabs.length) {
                tap(settings);
                showFloor(target);
            } else {
                showFloor(floorIndex);
            }
        },
        cancel() {
            seg.classList.remove('is-dragging');
            showFloor(floorIndex);
        }
    });

    // ---------- Sự kiện ----------
    track.addEventListener('click', e => {
        const tile = e.target.closest('.tile');
        if (tile) {
            tap(settings);
            countUse(tile.dataset.key);
            store.toggle(tile.dataset.key);
            return;
        }
        const allBtn = e.target.closest('.room__all');
        if (allBtn) {
            const room = home.rooms.get(allBtn.closest('.room').dataset.room);
            const turnOn = store.countOn(room.devices) === 0;
            tap(settings);
            store.setMany(room.devices.map(d => ({ key: d.key, on: turnOn })));
        }
    });

    seg.addEventListener('click', e => {
        const btn = e.target.closest('button');
        if (btn) goFloor(Number(btn.dataset.index));
    });

    $('#sceneChips', root).addEventListener('click', e => {
        const chip = e.target.closest('.chip');
        if (!chip) return;
        const scene = scenes.get(chip.dataset.scene);
        tap(settings);
        store.setMany(scene.actions);
        scenes.activate(scene.id);
        toast(`Đã chạy "${scene.name}"`, 'success');
    });

    $('#allOff', root).addEventListener('click', () => {
        tap(settings);
        store.setMany(home.allDevices.map(d => ({ key: d.key, on: false })));
        toast('Đã tắt tất cả', 'success');
    });

    const onResize = () => placeTrack();
    window.addEventListener('resize', onResize);

    // ---------- Nghe thay đổi ----------
    const offStore = store.subscribe(event => {
        if (event.type === 'status') drawStatus();
        if (event.type === 'device') {
            const device = home.devices.get(event.key);
            if (!device) return;
            drawTile(event.key);
            drawRoomMeta(device.room);
            drawHero();
        }
    });
    const offScenes = scenes.onChange(drawChips);

    drawStatus();
    drawChips();
    home.allDevices.forEach(d => drawTile(d.key));
    home.rooms.forEach(drawRoomMeta);
    drawHero();
    showFloor(floorIndex, false);
    // Điện thoại: mở màn hình Nhà thì các khối nổi lên lần lượt
    riseIn([$('#hero', root), $('.quick', root), ...$$('.favs, .room, .stairs', pages[floorIndex])], { from: 60 });

    return () => {
        offStore();
        offScenes();
        stairsCleanups.forEach(fn => fn());
        clearTimeout(settleTimer);
        window.removeEventListener('resize', onResize);
    };
}
