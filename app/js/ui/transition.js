// =============================================================
// TRANSITION - chuyển trang kiểu iOS (chồng lớp + thị sai)
// -------------------------------------------------------------
//   Đi tới (tab sau): trang MỚI trượt từ phải vào, ĐÈ lên trang cũ (có bóng đổ);
//                     trang cũ chỉ lùi chậm ~30% và tối dần.
//   Quay lại:         trang HIỆN TẠI trượt sang phải, lộ trang trước ở bên dưới
//                     (trang dưới tiến ra từ chỗ lùi, sáng dần).
//
// Cách làm: trong lúc chuyển, mỗi trang nằm trên một "tấm" toàn màn hình có nền
// giống hệt nền app (để trang trên che được trang dưới). Chỉ đổi transform/opacity
// -> card đồ họa tự xử lý, không bắt trình duyệt sắp xếp lại bố cục.
// =============================================================

const PARALLAX = 0.3; // trang dưới chỉ dịch 30% quãng đường
const DIM = 0.3;      // trang dưới tối tối đa 30%

function makeStage(host, view, scrollY) {
    const bg = document.getElementById('bg');
    const stage = document.createElement('div');
    stage.className = `${bg.className} stage`;
    const image = bg.style.getPropertyValue('--bg-image');
    if (image) stage.style.setProperty('--bg-image', image);

    const inner = document.createElement('div');
    inner.className = 'app stage__app';
    inner.style.transform = `translateY(${-scrollY}px)`;
    inner.appendChild(view);
    // Lớp tối phủ lên trang bên dưới: phần tử riêng, đổi opacity trực tiếp.
    // (KHÔNG dùng biến CSS: biến CSS lan xuống mọi phần tử con -> mỗi khung hình
    //  trình duyệt phải tính lại kiểu cho cả trang, đó là nguyên nhân giật.)
    const shade = document.createElement('div');
    shade.className = 'stage__shade';
    stage.append(inner, shade);
    host.appendChild(stage);
    view.classList.add('is-moving'); // tạm tắt kính mờ cho nhẹ
    return { stage, shade };
}

/**
 * Bắt đầu chuyển từ fromView (đang hiện) sang toView (trang mới, đang trống).
 * dir = +1 đi tới, -1 quay lại. Trả về { set(p), done(keepTo) } với p: 0 -> 1.
 */
export function beginTransition(fromView, toView, dir) {
    const scrollY = window.scrollY;
    // Khung chứa 2 tấm. Máy tính: cắt bỏ phần dưới menu trái để trang không trượt
    // qua bên dưới lớp kính mờ của menu (làm mờ lại vùng lớn mỗi khung hình rất nặng).
    const host = document.createElement('div');
    host.className = 'stage-host';
    document.body.appendChild(host);
    const from = makeStage(host, fromView, scrollY);
    const to = makeStage(host, toView, 0);
    const fromStage = from.stage;
    const toStage = to.stage;
    (dir > 0 ? toStage : fromStage).classList.add('stage--top');
    (dir > 0 ? fromStage : toStage).classList.add('stage--under');
    const W = window.innerWidth;

    function set(p) {
        const q = Math.max(0, Math.min(1, p));
        if (dir > 0) {
            toStage.style.transform = `translate3d(${W * (1 - q)}px, 0, 0)`;
            fromStage.style.transform = `translate3d(${-PARALLAX * W * q}px, 0, 0)`;
            from.shade.style.opacity = String(DIM * q);
        } else {
            fromStage.style.transform = `translate3d(${W * q}px, 0, 0)`;
            toStage.style.transform = `translate3d(${-PARALLAX * W * (1 - q)}px, 0, 0)`;
            to.shade.style.opacity = String(DIM * (1 - q));
        }
    }
    set(0);

    return {
        set,
        scrollY,
        /** Dọn các tấm, trả trang về cho router (router tự gắn trang nào vào #app). */
        done() {
            fromView.classList.remove('is-moving');
            toView.classList.remove('is-moving');
            host.remove();
        }
    };
}
