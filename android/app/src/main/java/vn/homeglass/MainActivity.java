package vn.homeglass;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ContentValues;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.util.Base64;
import android.view.Display;
import android.view.View;
import android.view.WindowManager;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.widget.Toast;
import android.window.OnBackInvokedDispatcher;

import java.io.OutputStream;

/**
 * HomeGlass cho Android: mở app web HomeGlass TOÀN MÀN HÌNH (không thanh trình duyệt).
 * <p>
 * - Giao diện + tính năng lấy từ GitHub Pages: sửa web là app tự có bản mới.
 * - Đăng nhập, cấu hình, kịch bản... đồng bộ qua máy chủ MQTT như trên web.
 * - Chỉ mở trang của HomeGlass bên trong app; link khác (Telegram, GitHub...) mở bằng app ngoài.
 * - Mất mạng: app web tự mở bản đã lưu (service worker); chưa từng mở thì hiện trang báo mất mạng.
 * - Tải file (sao lưu, số liệu nhiệt độ) lưu vào Tải xuống/HomeGlass; chọn file (khôi phục, ảnh nền) dùng bộ chọn file của máy.
 */
public class MainActivity extends Activity {

    private static final String HOME = "https://thaidat-deptrai.github.io/HomeGlass/app/";
    private static final String SITE_HOST = "thaidat-deptrai.github.io";
    private static final String SITE_PATH = "/HomeGlass/";
    private static final int PICK_FILE = 1;
    private static final int MAX_SAVE_BYTES = 20 * 1024 * 1024;

    // Trang web tạo file bằng <a download href="blob:..."> rồi click(): WebView không tự tải được,
    // nên chặn lại, đọc nội dung blob rồi đưa cho Android lưu vào Tải xuống.
    private static final String DOWNLOAD_PATCH =
            "(function(){if(window.__hgDl)return;window.__hgDl=1;"
            + "var c=HTMLAnchorElement.prototype.click;"
            + "HTMLAnchorElement.prototype.click=function(){"
            + "var a=this;if(!(a.download&&a.href&&a.href.indexOf('blob:')===0&&window.HGAndroid))return c.apply(a,arguments);"
            + "var n=a.download;fetch(a.href).then(function(r){return r.blob();}).then(function(b){"
            + "var f=new FileReader();f.onload=function(){var d=f.result;HGAndroid.save(n,b.type||'application/octet-stream',d.substring(d.indexOf(',')+1));};"
            + "f.readAsDataURL(b);}).catch(function(){HGAndroid.fail(n);});};})();";

    private WebView web;
    private ValueCallback<Uri[]> fileCallback;

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(0xFF0A0F20);
        web = new WebView(this);
        root.addView(web, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        setContentView(root);
        fitSystemBars(root);
        preferFastestRefresh();

        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setMediaPlaybackRequiresUserGesture(false);   // tiếng "tách" khi bấm
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(false);
        s.setUserAgentString(s.getUserAgentString() + " HomeGlassApp/1.0");

        web.addJavascriptInterface(new Bridge(), "HGAndroid");
        web.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest req) {
                Uri u = req.getUrl();
                if (isOurs(u)) return false;
                openOutside(u);
                return true;
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                if (isOurs(Uri.parse(url))) view.evaluateJavascript(DOWNLOAD_PATCH, null);
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest req, WebResourceError err) {
                if (req.isForMainFrame()) showOffline();
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> cb, FileChooserParams params) {
                if (fileCallback != null) fileCallback.onReceiveValue(null);
                fileCallback = cb;
                try {
                    startActivityForResult(params.createIntent(), PICK_FILE);
                } catch (ActivityNotFoundException e) {
                    fileCallback = null;
                    cb.onReceiveValue(null);
                    toast("Máy không có ứng dụng chọn file");
                }
                return true;
            }
        });

        if (Build.VERSION.SDK_INT >= 33) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::goBack);
        }

        if (saved != null) web.restoreState(saved);
        else web.loadUrl(HOME);
    }

    /** Nội dung nằm giữa thanh trạng thái và thanh điều hướng (Android 15+ bắt vẽ tràn viền). */
    private void fitSystemBars(View root) {
        if (Build.VERSION.SDK_INT < 30) return;
        getWindow().setDecorFitsSystemWindows(false);
        root.setOnApplyWindowInsetsListener((v, in) -> {
            android.graphics.Insets b = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
            v.setPadding(b.left, b.top, b.right, b.bottom);
            return WindowInsets.CONSUMED;
        });
        WindowInsetsController c = getWindow().getInsetsController();
        if (c != null) {
            // Nền tối -> chữ / biểu tượng thanh trạng thái màu sáng
            c.setSystemBarsAppearance(0, WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
        }
    }

    /**
     * Xin tần số quét cao nhất màn hình hỗ trợ (vd 120 Hz) khi đang mở app: cuộn, vuốt mượt hơn.
     * Chỉ áp dụng lúc app đang hiện; thoát app là máy tự về chế độ tiết kiệm pin như cũ.
     */
    @SuppressWarnings("deprecation")
    private void preferFastestRefresh() {
        Display d = Build.VERSION.SDK_INT >= 30 ? getDisplay() : getWindowManager().getDefaultDisplay();
        if (d == null) return;
        Display.Mode cur = d.getMode(), best = cur;
        for (Display.Mode m : d.getSupportedModes()) {
            if (m.getPhysicalWidth() == cur.getPhysicalWidth() && m.getPhysicalHeight() == cur.getPhysicalHeight()
                    && m.getRefreshRate() > best.getRefreshRate()) best = m;
        }
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        lp.preferredDisplayModeId = best.getModeId();
        lp.preferredRefreshRate = best.getRefreshRate();
        getWindow().setAttributes(lp);
        // Android 15+: báo hệ thống khung web cần nhịp vẽ cao khi đang chuyển động (đứng yên thì không vẽ, không tốn)
        if (Build.VERSION.SDK_INT >= 35) web.setRequestedFrameRate(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH);
    }

    private static boolean isOurs(Uri u) {
        return u != null && "https".equals(u.getScheme()) && SITE_HOST.equals(u.getHost())
                && u.getPath() != null && u.getPath().startsWith(SITE_PATH);
    }

    private void openOutside(Uri u) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, u));
        } catch (ActivityNotFoundException e) {
            toast("Không mở được liên kết này");
        }
    }

    private void showOffline() {
        String html = "<!doctype html><html lang='vi'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                + "<style>body{margin:0;min-height:100vh;display:grid;place-items:center;background:#0a0f20;color:#e8ecf7;font-family:sans-serif;text-align:center}"
                + "a{display:inline-block;margin-top:18px;padding:12px 22px;border-radius:999px;background:#3b6cff;color:#fff;text-decoration:none;font-weight:600}"
                + "p{color:#9aa3b8;max-width:280px;line-height:1.5}</style></head><body><div><h2>Chưa kết nối mạng</h2>"
                + "<p>HomeGlass cần mạng cho lần mở đầu tiên. Bật WiFi hoặc dữ liệu di động rồi thử lại.</p>"
                + "<a href='" + HOME + "'>Thử lại</a></div></body></html>";
        web.loadDataWithBaseURL(HOME, html, "text/html", "utf-8", null);
    }

    private void goBack() {
        if (web.canGoBack()) web.goBack();
        else moveTaskToBack(true);   // giữ app chạy nền như app thường, mở lại là thấy ngay
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {   // Android 12 trở xuống
        goBack();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_FILE || fileCallback == null) return;
        fileCallback.onReceiveValue(WebChromeClient.FileChooserParams.parseResult(result, data));
        fileCallback = null;
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        web.saveState(out);
    }

    @Override
    protected void onResume() {
        super.onResume();
        web.resumeTimers();
        web.onResume();
    }

    /**
     * Thu app xuống nền: dừng hẳn JavaScript + bộ hẹn giờ -> không tốn CPU / pin.
     * Kết nối tới nhà tự rớt sau ít phút và app tự nối lại ngay khi mở lên (vài giây).
     * Cảnh báo lúc tắt app vẫn có qua Telegram / đảo IslandDrop.
     */
    @Override
    protected void onPause() {
        web.onPause();
        web.pauseTimers();
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        web.destroy();
        super.onDestroy();
    }

    private void toast(String text) {
        runOnUiThread(() -> Toast.makeText(this, text, Toast.LENGTH_SHORT).show());
    }

    /** Cầu nối cho trang HomeGlass: chỉ đúng việc lưu file người dùng vừa bấm tải. */
    private final class Bridge {
        @JavascriptInterface
        public void save(String name, String mime, String base64) {
            try {
                byte[] data = Base64.decode(base64, Base64.DEFAULT);
                if (data.length > MAX_SAVE_BYTES) throw new IllegalArgumentException("quá lớn");
                String safe = name == null || name.isEmpty() ? "homeglass" : name.replaceAll("[\\\\/:*?\"<>|]", "_");
                if (safe.length() > 100) safe = safe.substring(0, 100);
                ContentValues v = new ContentValues();
                v.put(MediaStore.MediaColumns.DISPLAY_NAME, safe);
                v.put(MediaStore.MediaColumns.MIME_TYPE, mime);
                v.put(MediaStore.MediaColumns.RELATIVE_PATH, "Download/HomeGlass");
                Uri uri = getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
                if (uri == null) throw new IllegalStateException("không tạo được file");
                try (OutputStream os = getContentResolver().openOutputStream(uri)) {
                    if (os == null) throw new IllegalStateException("không ghi được file");
                    os.write(data);
                }
                toast("Đã lưu vào Tải xuống/HomeGlass: " + safe);
            } catch (Exception e) {
                toast("Không lưu được file");
            }
        }

        @JavascriptInterface
        public void fail(String name) {
            toast("Không lưu được file");
        }
    }
}
