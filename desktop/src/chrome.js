// =============================================================
// Khung cửa sổ "tràn viền" cho app Windows (app tự chèn vào trang, web không cần biết)
//   - Không có thanh tiêu đề: nội dung tràn hết cửa sổ.
//   - Mép trên (dải mỏng 14px): kéo để di chuyển cửa sổ, bấm đúp = phóng to / thu lại.
//   - 3 nút  ─  ☐  ✕  ở góc trên bên phải, trong suốt: rê chuột tới nút nào thì CHỈ nút đó hiện.
//   - 4 cạnh + 4 góc (5px): kéo để đổi kích thước.
// Nằm trong shadow DOM -> CSS của web không ảnh hưởng, và ngược lại.
// =============================================================
(() => {
    if (window.top !== window || window.__hgChrome) return;
    window.__hgChrome = true;
    const send = (a, d) => { try { window.ipc.postMessage(JSON.stringify({ t: 'win', a, d })); } catch (e) {} };

    const ICON = {
        min: '<svg viewBox="0 0 10 10"><path d="M1 5.5h8"/></svg>',
        max: '<svg viewBox="0 0 10 10"><rect x="1.5" y="1.5" width="7" height="7" rx="1"/></svg>',
        restore: '<svg viewBox="0 0 10 10"><rect x="1.5" y="3" width="5.5" height="5.5" rx="1"/><path d="M3.5 3V2.2a.7.7 0 0 1 .7-.7h3.6a.7.7 0 0 1 .7.7v3.6a.7.7 0 0 1-.7.7H7"/></svg>',
        close: '<svg viewBox="0 0 10 10"><path d="M1.5 1.5l7 7M8.5 1.5l-7 7"/></svg>'
    };

    function build() {
        const host = document.createElement('hg-window-chrome');
        const root = host.attachShadow({ mode: 'closed' });
        root.innerHTML = `
<style>
    :host { all: initial; }
    .drag { position: fixed; top: 0; left: 6px; right: 150px; height: 14px; z-index: 2147483646; }
    .edge { position: fixed; z-index: 2147483647; }
    .n  { top: 0; left: 8px; right: 8px; height: 4px; cursor: n-resize; }
    .s  { bottom: 0; left: 8px; right: 8px; height: 5px; cursor: s-resize; }
    .w  { left: 0; top: 8px; bottom: 8px; width: 5px; cursor: w-resize; }
    .e  { right: 0; top: 8px; bottom: 8px; width: 5px; cursor: e-resize; }
    .nw { top: 0; left: 0; width: 8px; height: 8px; cursor: nw-resize; }
    .ne { top: 0; right: 0; width: 8px; height: 8px; cursor: ne-resize; }
    .sw { bottom: 0; left: 0; width: 8px; height: 8px; cursor: sw-resize; }
    .se { bottom: 0; right: 0; width: 8px; height: 8px; cursor: se-resize; }
    :host(.max) .edge { display: none; }
    .btns { position: fixed; top: 0; right: 0; z-index: 2147483647; display: flex; height: 32px; }
    button {
        all: unset; width: 46px; height: 32px; display: grid; place-items: center;
        color: #f2f4fa; cursor: default;
        opacity: 0; transform: translateY(-4px);
        transition: opacity 0.14s ease, transform 0.2s cubic-bezier(0.32, 0.72, 0, 1), background-color 0.12s;
    }
    button:hover, button:focus-visible {
        opacity: 1; transform: none;
        background: rgba(18, 22, 38, 0.66);
        -webkit-backdrop-filter: blur(14px) saturate(140%); backdrop-filter: blur(14px) saturate(140%);
    }
    button:active { background: rgba(60, 66, 90, 0.8); }
    button.close { border-bottom-left-radius: 0; }
    button.close:hover { background: #e81123; }
    button.close:active { background: #b20f1d; }
    svg { width: 10px; height: 10px; fill: none; stroke: currentColor; stroke-width: 1.1; }
</style>
<div class="drag"></div>
<div class="edge n" data-d="n"></div><div class="edge s" data-d="s"></div>
<div class="edge w" data-d="w"></div><div class="edge e" data-d="e"></div>
<div class="edge nw" data-d="nw"></div><div class="edge ne" data-d="ne"></div>
<div class="edge sw" data-d="sw"></div><div class="edge se" data-d="se"></div>
<div class="btns">
    <button class="min" title="Thu nhỏ">${ICON.min}</button>
    <button class="max" title="Phóng to">${ICON.max}</button>
    <button class="close" title="Đóng (app vẫn chạy dưới khay)">${ICON.close}</button>
</div>`;

        const drag = root.querySelector('.drag');
        drag.addEventListener('pointerdown', e => { if (e.button === 0 && e.detail < 2) send('drag'); });
        drag.addEventListener('dblclick', () => send('max'));
        root.querySelectorAll('.edge').forEach(el => el.addEventListener('pointerdown', e => {
            if (e.button === 0) send('resize', el.dataset.d);
        }));
        root.querySelector('.min').addEventListener('click', () => send('min'));
        root.querySelector('.max').addEventListener('click', () => send('max'));
        root.querySelector('.close').addEventListener('click', () => send('close'));

        // App báo cửa sổ đang phóng to hay không -> đổi biểu tượng nút giữa, ẩn viền kéo cỡ
        window.__hgWindowState = max => {
            host.classList.toggle('max', !!max);
            const b = root.querySelector('.max');
            b.innerHTML = max ? ICON.restore : ICON.max;
            b.title = max ? 'Thu lại' : 'Phóng to';
        };
        document.documentElement.appendChild(host);
        send('ready');
    }

    if (document.documentElement) build();
    else document.addEventListener('readystatechange', build, { once: true });
})();
