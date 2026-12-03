// =============================================================
// SERVICE WORKER - cho app mở được khi mất mạng
// -------------------------------------------------------------
// Nguyên tắc: KHÔNG BAO GIỜ kẹt bản cũ.
//   - Trang chính (index.html): luôn hỏi mạng trước. Có mạng -> bản mới nhất,
//     mất mạng -> bản đã lưu. Đổi HG_VERSION là điện thoại nhận bản mới ngay.
//   - File có "?v=<phiên bản>" (CSS/JS): tên đổi theo phiên bản nên nội dung
//     không bao giờ đổi -> lấy trong máy trước cho nhanh. File bản cũ bị xóa.
//   - Font/icon từ CDN: đường dẫn có số phiên bản cố định -> lấy trong máy trước.
//   - Còn lại cùng trang (manifest, icon, config/home.json…): hỏi mạng trước.
//   - Kết nối MQTT (WebSocket) và trang khác: không đụng tới.
// File này hiếm khi phải sửa: cập nhật app chỉ cần tăng HG_VERSION trong index.html.
// =============================================================

const CACHE = 'hg-shell';
const CDN_HOSTS = ['fonts.googleapis.com', 'fonts.gstatic.com', 'cdnjs.cloudflare.com'];
const NETWORK_WAIT = 4000; // mạng chập chờn quá 4 giây -> mở bản đã lưu (nếu có)
// Máy đang sửa code (localhost): luôn hỏi mạng trước, để sửa CSS/JS là thấy ngay
const DEV = ['localhost', '127.0.0.1'].includes(self.location.hostname);

self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));

// Trang gửi danh sách file của phiên bản đang chạy -> lưu sẵn để lần sau mất mạng vẫn mở được
self.addEventListener('message', e => {
    if (e.data?.type === 'precache') e.waitUntil(precache(e.data.urls || [], String(e.data.version || '')));
});

async function precache(urls, version) {
    const cache = await caches.open(CACHE);
    await Promise.all(urls.map(async url => {
        if (await cache.match(url)) return;
        try {
            const res = await fetch(url, { cache: 'no-cache' });
            if (res.ok || res.type === 'opaque') await cache.put(url, res);
        } catch { /* mất mạng: lần sau lưu */ }
    }));
    // Xóa file của phiên bản cũ
    if (!version) return;
    for (const req of await cache.keys()) {
        const v = new URL(req.url).searchParams.get('v');
        if (v && v !== version && new URL(req.url).origin === self.location.origin) await cache.delete(req);
    }
}

self.addEventListener('fetch', e => {
    const req = e.request;
    if (req.method !== 'GET') return;
    const url = new URL(req.url);
    // Yêu cầu tự gắn "?t=<giờ>" để luôn lấy bản mới (vd danh sách firmware): để trình duyệt tự lo,
    // không lưu - nếu lưu thì mỗi lần 1 địa chỉ khác nhau, bộ nhớ đệm phình mãi.
    if (url.searchParams.has('t')) return;
    if (url.origin === self.location.origin) {
        if (req.mode === 'navigate') e.respondWith(networkFirst(new Request(url.href, { cache: 'no-cache' }), true));
        else if (url.searchParams.has('v') && !DEV) e.respondWith(cacheFirst(req));
        else e.respondWith(networkFirst(req, false));
    } else if (CDN_HOSTS.includes(url.hostname)) {
        e.respondWith(cacheFirst(req));
    }
});

async function cacheFirst(req) {
    const cache = await caches.open(CACHE);
    const hit = await cache.match(req);
    if (hit) return hit;
    const res = await fetch(req);
    if (res.ok || res.type === 'opaque') cache.put(req, res.clone());
    return res;
}

async function networkFirst(req, isPage) {
    const cache = await caches.open(CACHE);
    const saved = () => isPage
        ? cache.match(req, { ignoreSearch: true }).then(hit => hit || cache.match('./'))
        : cache.match(req);
    const network = fetch(req).then(res => {
        if (res.ok && res.type === 'basic') cache.put(req, res.clone());
        return res;
    });
    network.catch(() => {}); // đã mở bản lưu rồi mà mạng mới báo lỗi: bỏ qua
    try {
        // Mạng chậm quá lâu mà đã có bản lưu -> mở bản lưu (lần mở sau sẽ có bản mới)
        const timeout = new Promise(resolve => setTimeout(resolve, NETWORK_WAIT, null));
        const first = await Promise.race([network, timeout]);
        if (first) return first;
        return (await saved()) || await network;
    } catch {
        const hit = await saved();
        if (hit) return hit;
        throw new Error('offline');
    }
}
