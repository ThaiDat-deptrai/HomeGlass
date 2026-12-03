// =============================================================
// WHEEL - lăn chuột trên các thanh chọn để đổi lựa chọn (máy tính)
// -------------------------------------------------------------
// Rê chuột lên thanh "Tầng 1 | Cầu thang | Tầng 2", thanh "1 giờ | 6 giờ | 24 giờ",
// các thanh chọn dạng viên thuốc khác, hoặc menu bên trái -> lăn chuột:
//   lăn xuống / sang phải = mục kế tiếp, lăn lên / sang trái = mục trước.
// Dùng lại đúng cú "bấm" của mục đó nên mọi hiệu ứng đều chạy như khi bấm tay.
//
// Mỗi CÚ LĂN chỉ đi 1 mục (lăn nhanh nhiều nấc không nhảy qua nhiều mục):
//   - Đã đổi 1 mục thì các nấc lăn tiếp theo bị bỏ qua cho tới khi
//     ngừng lăn một chút (QUIET_MS) -> lần lăn sau mới đi tiếp.
//   - Cứ lăn liên tục không ngừng: chờ hiệu ứng chuyển xong (HOLD_MS) mới đi
//     thêm 1 mục -> đi chậm rãi từng mục, nhìn kịp.
// =============================================================

const STEP_DELTA = 50;  // lăn bao nhiêu thì đổi 1 mục (1 nấc bánh xe chuột thường ~100)
const QUIET_MS = 200;   // ngừng lăn lâu chừng này = cú lăn mới
const MIN_GAP_MS = { tab: 420, seg: 260 }; // 2 lần đổi cách nhau ít nhất (kể cả lăn từng nấc nhanh)
const HOLD_MS = { tab: 750, seg: 480 };    // lăn liên tục: chờ chừng này mới đi thêm 1 mục

export function enableWheelSwitch() {
    let acc = 0;
    let lastTarget = null;
    let lastEvent = 0;
    let lastFire = -Infinity;
    let locked = false; // đã đổi 1 mục trong cú lăn này

    window.addEventListener('wheel', e => {
        const bar = e.target.closest('.segmented, .tabbar__links');
        if (!bar || e.ctrlKey) return; // ctrl + lăn = phóng to trang, để nguyên
        e.preventDefault(); // đang ở trên thanh chọn: lăn để đổi mục, không cuộn trang

        const now = performance.now();
        if (bar !== lastTarget || now - lastEvent > QUIET_MS) {
            acc = 0;
            locked = false;
            lastTarget = bar;
        }
        lastEvent = now;

        const kind = bar.classList.contains('tabbar__links') ? 'tab' : 'seg';
        if (now - lastFire < MIN_GAP_MS[kind]) return;
        if (locked) {
            if (now - lastFire < HOLD_MS[kind]) return;
            locked = false;
            acc = 0;
        }

        // Một số chuột / trình duyệt báo theo "dòng" thay vì pixel
        const unit = e.deltaMode === 1 ? 33 : e.deltaMode === 2 ? 400 : 1;
        acc += (Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX) * unit;
        if (Math.abs(acc) < STEP_DELTA) return;

        const dir = Math.sign(acc);
        acc = 0;
        locked = true;
        lastFire = now;

        const items = kind === 'tab'
            ? [...bar.querySelectorAll('a')]
            : [...bar.querySelectorAll('button:not([disabled])')];
        // Menu trái: lấy mục hiện tại theo địa chỉ trang (đổi ngay khi bấm), vì dấu "đang chọn"
        // chỉ chuyển sau khi hiệu ứng chuyển trang chạy xong
        const hash = location.hash || '#/';
        const selected = items.findIndex(el => el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-current') === 'page');
        const byHash = kind === 'tab' ? items.findIndex(el => el.getAttribute('href') === hash) : -1;
        const current = byHash >= 0 ? byHash : selected; // màn hình con (vd Quản lý): theo mục cha
        const next = items[Math.max(0, Math.min(items.length - 1, current + dir))];
        if (next && next !== items[current]) next.click();
    }, { passive: false });
}

// =============================================================
// ĐIỆN THOẠI: lướt ngón tay dọc thanh chọn -> mục được chọn chạy theo ngón tay
// (giống thanh chọn của iPhone). Dùng cho mọi thanh viên thuốc + thanh tab dưới cùng.
// =============================================================
const BARS = '.segmented, .tabbar__links';
const SLIDE_LOCK = 8; // px: lướt ngang bao nhiêu thì nhận là đang lướt trên thanh

const itemsOf = bar => (bar.classList.contains('tabbar__links')
    ? [...bar.querySelectorAll('a')]
    : [...bar.querySelectorAll('button:not([disabled])')]);

const selectedOf = bar => itemsOf(bar).find(el => el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-current') === 'page') || null;

/** Mục nằm dưới ngón tay (lướt quá 2 đầu thì lấy mục đầu / cuối). */
function itemAt(bar, x) {
    const items = itemsOf(bar);
    if (!items.length) return null;
    const rects = items.map(el => el.getBoundingClientRect());
    if (x <= rects[0].left) return items[0];
    if (x >= rects[rects.length - 1].right) return items[items.length - 1];
    return items.find((el, i) => x >= rects[i].left && x <= rects[i].right) || null;
}

export function enableTouchSlide() {
    let bar = null;
    let id = null;
    let x0 = 0;
    let y0 = 0;
    let sliding = false;
    let last = null;
    let swallowUntil = 0;

    window.addEventListener('pointerdown', e => {
        bar = null;
        if (e.pointerType === 'mouse') return;
        const b = e.target.closest?.(BARS);
        if (!b) return;
        bar = b;
        id = e.pointerId;
        x0 = e.clientX;
        y0 = e.clientY;
        sliding = false;
        last = selectedOf(b);
    }, true);

    window.addEventListener('pointermove', e => {
        if (!bar || e.pointerId !== id) return;
        if (!sliding) {
            const dx = Math.abs(e.clientX - x0);
            const dy = Math.abs(e.clientY - y0);
            if (dy > SLIDE_LOCK && dy > dx) { bar = null; return; } // đang cuộn dọc: bỏ
            if (dx < SLIDE_LOCK) return;
            sliding = true;
        }
        e.hgSwipeClaimed = true; // báo cho cử chỉ vuốt trang: cú này đã có chủ
        const item = itemAt(bar, e.clientX);
        if (item && item !== last) {
            last = item;
            item.click(); // dùng đúng cú "bấm" của mục đó -> mọi hiệu ứng, tiếng, rung đều chạy
        }
    }, true);

    const end = e => {
        if (!bar || e.pointerId !== id) return;
        if (sliding) swallowUntil = performance.now() + 350; // chặn cú click đi kèm lúc nhấc tay
        bar = null;
        sliding = false;
    };
    window.addEventListener('pointerup', end, true);
    window.addEventListener('pointercancel', end, true);

    window.addEventListener('click', e => {
        if (e.isTrusted && performance.now() < swallowUntil && e.target.closest?.(BARS)) {
            e.preventDefault();
            e.stopPropagation();
        }
    }, true);
}
