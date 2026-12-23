package com.slamcar.btremote;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import com.slamcar.btremote.bridge.WebBridge;
import com.slamcar.btremote.link.BleLink;
import com.slamcar.btremote.link.LinkManager;
import com.slamcar.btremote.link.SppLink;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;

/**
 * WebView 壳。
 *
 * 前端放在 assets/app_phone/，用 https://slamcar.local/ 这个虚拟源加载：
 * file:// 下 ES module（<script type="module">）会被 CORS 拦掉，
 * 而自定义方案必须提供一个「安全上下文」源，不能走 http/file。
 * 请求由 shouldInterceptRequest 直接从 assets 读，完全离线、无 INTERNET 权限。
 */
public class MainActivity extends Activity {

    private static final String APP_ORIGIN = "https://slamcar.local/";
    private static final String ASSET_ROOT = "app_phone/";
    private static final int REQ_BLUETOOTH = 1001;

    private WebView webView;
    private WebBridge bridge;
    private LinkManager links;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        webView = new WebView(this);
        setContentView(webView);

        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        settings.setMediaPlaybackRequiresUserGesture(false);

        webView.setWebViewClient(new WebViewClient() {
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                return loadFromAssets(request.getUrl());
            }
        });

        links = new LinkManager();
        links.register(new SppLink(this));
        links.register(new BleLink(this));
        bridge = new WebBridge(webView, links);
        webView.addJavascriptInterface(bridge, "AppLinkAndroid");

        requestBluetoothPermissions();
        webView.loadUrl(APP_ORIGIN + "index.html");
    }

    // ========================================================================
    // 虚拟源 → assets
    // ========================================================================

    private WebResourceResponse loadFromAssets(Uri uri) {
        if (!"slamcar.local".equals(uri.getHost())) {
            return null;
        }
        String path = uri.getPath();
        if (path == null || path.isEmpty() || "/".equals(path)) {
            path = "/index.html";
        }
        String relative = path.startsWith("/") ? path.substring(1) : path;
        if (relative.isEmpty() || relative.contains("..")) {
            return null;
        }

        String assetPath = ASSET_ROOT + relative;
        try (InputStream in = getAssets().open(assetPath)) {
            byte[] bytes = readAll(in);
            return new WebResourceResponse(
                    mimeFor(assetPath), StandardCharsets.UTF_8.name(),
                    new ByteArrayInputStream(bytes));
        } catch (IOException e) {
            return null;
        }
    }

    private static byte[] readAll(InputStream in) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        int n;
        while ((n = in.read(buffer)) != -1) {
            out.write(buffer, 0, n);
        }
        return out.toByteArray();
    }

    private static String mimeFor(String path) {
        if (path.endsWith(".html")) {
            return "text/html";
        }
        if (path.endsWith(".css")) {
            return "text/css";
        }
        if (path.endsWith(".js")) {
            return "application/javascript";
        }
        if (path.endsWith(".json")) {
            return "application/json";
        }
        if (path.endsWith(".svg")) {
            return "image/svg+xml";
        }
        return "application/octet-stream";
    }

    // ========================================================================
    // 权限
    // ========================================================================

    /**
     * Android 12+ 用 BLUETOOTH_SCAN / BLUETOOTH_CONNECT（neverForLocation，
     * 不需要定位）；12 以下扫描必须申请 ACCESS_FINE_LOCATION。
     */
    private void requestBluetoothPermissions() {
        String[] permissions;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            permissions = new String[] {
                    Manifest.permission.BLUETOOTH_SCAN,
                    Manifest.permission.BLUETOOTH_CONNECT
            };
        } else {
            permissions = new String[] { Manifest.permission.ACCESS_FINE_LOCATION };
        }

        java.util.List<String> missing = new java.util.ArrayList<>();
        for (String permission : permissions) {
            if (checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) {
                missing.add(permission);
            }
        }
        if (!missing.isEmpty()) {
            requestPermissions(missing.toArray(new String[0]), REQ_BLUETOOTH);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQ_BLUETOOTH) {
            return;
        }
        for (int result : grantResults) {
            if (result != PackageManager.PERMISSION_GRANTED) {
                Toast.makeText(this, "缺少蓝牙权限，扫描和连接不可用", Toast.LENGTH_LONG).show();
                return;
            }
        }
    }

    // ========================================================================
    // 生命周期：退后台必须停车
    // ========================================================================

    @Override
    protected void onPause() {
        super.onPause();
        // 不依赖 JS 的 visibilitychange：原生层直接写 s，确保车不会继续跑
        if (bridge != null) {
            bridge.sendLifecycleStop();
        }
    }

    @Override
    public void onBackPressed() {
        // 返回键不销毁 App：退到后台并触发 onPause 停车
        moveTaskToBack(true);
    }

    @Override
    protected void onDestroy() {
        if (bridge != null) {
            bridge.sendLifecycleStop();
        }
        if (links != null) {
            links.disconnect();
        }
        if (bridge != null) {
            bridge.destroy();
        }
        if (webView != null) {
            webView.destroy();
        }
        super.onDestroy();
    }
}
