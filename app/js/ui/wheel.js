// =============================================================
// WHEEL - lăn chuột trên các thanh chọn để đổi lựa chọn (máy tính)
// -------------------------------------------------------------
// Rê chuột lên thanh "Tầng 1 | Cầu thang | Tầng 2", thanh "Tự động | Sáng | Tối",
// các thanh chọn dạng viên thuốc khác, hoặc menu bên trái -> lăn chuột:
//   lăn xuống / sang phải = đi tới, lăn lên / sang trái = đi lùi.
//
// Lăn TRƠN như cuộn trang: viên chọn trượt liền mạch theo bánh xe
// (1 nấc ≈ 1 mục, lăn mạnh thì vụt qua nhiều mục, không khựng ở mục giữa).
// Ngừng lăn một chút (SETTLE_MS) -> dừng ở mục gần nhất và "bấm" mục đó 1 lần
// (dùng lại đúng cú bấm nên mọi hiệu ứng chạy như khi bấm tay; chuyển trang chỉ 1 lần).
// =============================================================

const PX_PER_ITEM = 100; // lăn bao nhiêu thì đi 1 mục (1 nấc bánh xe chuột thường = 100)
const SETTLE_MS = 200;   // ngừng lăn lâu chừng này thì chốt mục

/** Vị trí mục đang chọn. Menu trái: theo địa chỉ trang (đổi ngay khi bấm). */
function currentIndex(bar, items, kind) {
    if (kind === 'tab') {
        const hash = location.hash || '#/';
        const i = items.findIndex(el => el.getAttribute('href') === hash);
        if (i >= 0) return i;
    }
    // màn hình con (vd Quản lý thiết bị): theo mục cha đang sáng
    return items.findIndex(el => el.getAttribute('aria-selected') === 'true' || el.getAttribute('aria-current') === 'page');
}

export function enableWheelSwitch() {
    let s = null; // cú lăn đang diễn ra: { bar, items, from, pos, timer }

    function settle() {
        const { bar, items, from, pos } = s;
        s = null;
        bar.classList.remove('is-wheeling');
        const el = items[Math.round(pos)];
        if (el && el !== items[from] && !el.disabled) el.click();
        else bar.style.setProperty('--i', String(from)); // không đổi: viên chọn về chỗ cũ
    }

    window.addEventListener('wheel', e => {
        const bar = e.target.closest('.segmented, .tabbar__links');
        if (!bar || e.ctrlKey) return; // ctrl + lăn = phóng to trang, để nguyên
        e.preventDefault(); // đang ở trên thanh chọn: lăn để đổi mục, không cuộn trang

        if (s && s.bar !== bar) {
            clearTimeout(s.timer);
            settle();
        }
        if (!s) {
            const kind = bar.classList.contains('tabbar__links') ? 'tab' : 'seg';
            const items = kind === 'tab' ? [...bar.querySelectorAll('a')] : [...bar.querySelectorAll('button')];
            const from = currentIndex(bar, items, kind);
            if (from < 0 || items.length < 2) return;
            s = { bar, items, from, pos: from, timer: 0 };
            bar.classList.add('is-wheeling');
        }

        // Một số chuột / trình duyệt báo theo "dòng" thay vì pixel
        const unit = e.deltaMode === 1 ? 33 : e.deltaMode === 2 ? 400 : 1;
        const d = (Math.abs(e.deltaY) >= Math.abs(e.deltaX) ? e.deltaY : e.deltaX) * unit;
        s.pos = Math.max(0, Math.min(s.items.length - 1, s.pos + d / PX_PER_ITEM));
        bar.style.setProperty('--i', String(s.pos)); // viên chọn trượt theo (CSS lo cho mượt)

        clearTimeout(s.timer);
        s.timer = setTimeout(settle, SETTLE_MS);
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
