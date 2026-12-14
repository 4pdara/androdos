// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.content.Context;
import android.os.Build;
import android.webkit.WebSettings;

/**
 * android.webkit.WebSettings for one WebView, with Android WebView's
 * defaults. JavaScript, the user agent and DOM storage reach WebView2 (script
 * switch, user agent string, and without DOM storage window.localStorage and
 * sessionStorage are null as on Android); file and content access decide what
 * the provider serves for file:// and content:// URLs. The others are kept
 * and reported back; WebView2 has no switch for them (known gaps,
 * art/framework/WEBVIEW-HOST.md).
 */
final class Settings extends WebSettings {
    private final View2 view;
    private final Context context;
    private boolean javaScript, domStorage, database, geolocation = true, fileAccess, contentAccess = true,
            universalFromFiles, fileFromFiles, loadImages = true, blockNetworkImage, blockNetwork,
            supportZoom = true, builtInZoom, displayZoom = true, overview, smooth, overscrollBackground, saveForm = true,
            savePassword, thirdPartyCookies, lightTouch, wideViewPort, multipleWindows, openWindows, needFocus = true,
            mediaGesture = true, offscreen, safeBrowsing = true, videoOverlay, navDump, plugins, algorithmicDarkening;
    private int textZoom = 100, cacheMode = LOAD_DEFAULT, mixedContent = MIXED_CONTENT_NEVER_ALLOW, minFont = 8, minLogical = 8,
            defaultFont = 16, defaultFixed = 13, userAgentKind, disabledActionModes;
    private String userAgent, standard = "sans-serif", fixed = "monospace", sans = "sans-serif", serif = "serif",
            cursive = "cursive", fantasy = "fantasy", encoding = "UTF-8", databasePath = "";
    private ZoomDensity zoomDensity = ZoomDensity.MEDIUM;
    private LayoutAlgorithm layout = LayoutAlgorithm.NARROW_COLUMNS;
    private PluginState pluginState = PluginState.OFF;

    Settings(View2 view, Context context) {
        this.view = view;
        this.context = context;
        int target = context.getApplicationInfo().targetSdkVersion;
        // Android: file access is off by default from Android 11 (API 30) targets.
        fileAccess = target < Build.VERSION_CODES.R;
        universalFromFiles = target < Build.VERSION_CODES.JELLY_BEAN;
        fileFromFiles = target < Build.VERSION_CODES.JELLY_BEAN;
        mixedContent = target < Build.VERSION_CODES.LOLLIPOP ? MIXED_CONTENT_ALWAYS_ALLOW : MIXED_CONTENT_NEVER_ALLOW;
        thirdPartyCookies = target < Build.VERSION_CODES.LOLLIPOP;
    }

    synchronized String effectiveUserAgent() {
        return userAgent != null && !userAgent.isEmpty() ? userAgent : Engine.defaultUserAgent(context);
    }

    synchronized boolean javaScript() { return javaScript; }
    synchronized boolean domStorage() { return domStorage; }
    synchronized boolean fileAccess() { return fileAccess; }
    synchronized boolean contentAccess() { return contentAccess; }
    synchronized boolean blockNetwork() { return blockNetwork; }

    private void changed() {
        view.settingsChanged();
    }

    @Override public synchronized void setJavaScriptEnabled(boolean flag) { javaScript = flag; changed(); }
    @Override public synchronized boolean getJavaScriptEnabled() { return javaScript; }
    @Override public synchronized void setDomStorageEnabled(boolean flag) { domStorage = flag; changed(); }
    @Override public synchronized boolean getDomStorageEnabled() { return domStorage; }
    @Override public synchronized void setUserAgentString(String ua) { userAgent = ua; changed(); }
    @Override public synchronized String getUserAgentString() { return effectiveUserAgent(); }
    @Override public synchronized void setUserAgent(int ua) { userAgentKind = ua; }
    @Override public synchronized int getUserAgent() { return userAgentKind; }
    @Override public synchronized void setAllowFileAccess(boolean allow) { fileAccess = allow; }
    @Override public synchronized boolean getAllowFileAccess() { return fileAccess; }
    @Override public synchronized void setAllowContentAccess(boolean allow) { contentAccess = allow; }
    @Override public synchronized boolean getAllowContentAccess() { return contentAccess; }
    @Override public synchronized void setAllowUniversalAccessFromFileURLs(boolean flag) { universalFromFiles = flag; }
    @Override public synchronized boolean getAllowUniversalAccessFromFileURLs() { return universalFromFiles; }
    @Override public synchronized void setAllowFileAccessFromFileURLs(boolean flag) { fileFromFiles = flag; }
    @Override public synchronized boolean getAllowFileAccessFromFileURLs() { return fileFromFiles; }
    @Override public synchronized void setDatabaseEnabled(boolean flag) { database = flag; }
    @Override public synchronized boolean getDatabaseEnabled() { return database; }
    @Override public synchronized void setDatabasePath(String path) { databasePath = path; }
    @Override public synchronized String getDatabasePath() { return databasePath; }
    @Override public synchronized void setGeolocationEnabled(boolean flag) { geolocation = flag; }
    @Override public synchronized void setGeolocationDatabasePath(String path) {}
    @Override public synchronized void setLoadsImagesAutomatically(boolean flag) { loadImages = flag; }
    @Override public synchronized boolean getLoadsImagesAutomatically() { return loadImages; }
    @Override public synchronized void setBlockNetworkImage(boolean flag) { blockNetworkImage = flag; }
    @Override public synchronized boolean getBlockNetworkImage() { return blockNetworkImage; }
    @Override public synchronized void setBlockNetworkLoads(boolean flag) { blockNetwork = flag; }
    @Override public synchronized boolean getBlockNetworkLoads() { return blockNetwork; }
    @Override public synchronized void setSupportZoom(boolean support) { supportZoom = support; changed(); }
    @Override public synchronized boolean supportZoom() { return supportZoom; }
    @Override public synchronized void setBuiltInZoomControls(boolean enabled) { builtInZoom = enabled; changed(); }
    @Override public synchronized boolean getBuiltInZoomControls() { return builtInZoom; }
    @Override public synchronized void setDisplayZoomControls(boolean enabled) { displayZoom = enabled; }
    @Override public synchronized boolean getDisplayZoomControls() { return displayZoom; }
    @Override public synchronized void setMediaPlaybackRequiresUserGesture(boolean require) { mediaGesture = require; }
    @Override public synchronized boolean getMediaPlaybackRequiresUserGesture() { return mediaGesture; }
    @Override public synchronized void setLoadWithOverviewMode(boolean overview) { this.overview = overview; }
    @Override public synchronized boolean getLoadWithOverviewMode() { return overview; }
    @Override public synchronized void setEnableSmoothTransition(boolean enable) { smooth = enable; }
    @Override public synchronized boolean enableSmoothTransition() { return smooth; }
    @Override public synchronized void setUseWebViewBackgroundForOverscrollBackground(boolean view) { overscrollBackground = view; }
    @Override public synchronized boolean getUseWebViewBackgroundForOverscrollBackground() { return overscrollBackground; }
    @Override public synchronized void setSaveFormData(boolean save) { saveForm = save; }
    @Override public synchronized boolean getSaveFormData() { return saveForm; }
    @Override public synchronized void setSavePassword(boolean save) { savePassword = save; }
    @Override public synchronized boolean getSavePassword() { return savePassword; }
    @Override public synchronized void setTextZoom(int textZoom) { this.textZoom = textZoom; }
    @Override public synchronized int getTextZoom() { return textZoom; }
    @Override public synchronized void setAcceptThirdPartyCookies(boolean accept) { thirdPartyCookies = accept; }
    @Override public synchronized boolean getAcceptThirdPartyCookies() { return thirdPartyCookies; }
    @Override public synchronized void setDefaultZoom(ZoomDensity zoom) { zoomDensity = zoom; }
    @Override public synchronized ZoomDensity getDefaultZoom() { return zoomDensity; }
    @Override public synchronized void setLightTouchEnabled(boolean enabled) { lightTouch = enabled; }
    @Override public synchronized boolean getLightTouchEnabled() { return lightTouch; }
    @Override public synchronized void setUseWideViewPort(boolean use) { wideViewPort = use; }
    @Override public synchronized boolean getUseWideViewPort() { return wideViewPort; }
    @Override public synchronized void setSupportMultipleWindows(boolean support) { multipleWindows = support; }
    @Override public synchronized boolean supportMultipleWindows() { return multipleWindows; }
    @Override public synchronized void setLayoutAlgorithm(LayoutAlgorithm l) { layout = l; }
    @Override public synchronized LayoutAlgorithm getLayoutAlgorithm() { return layout; }
    @Override public synchronized void setStandardFontFamily(String font) { standard = font; }
    @Override public synchronized String getStandardFontFamily() { return standard; }
    @Override public synchronized void setFixedFontFamily(String font) { fixed = font; }
    @Override public synchronized String getFixedFontFamily() { return fixed; }
    @Override public synchronized void setSansSerifFontFamily(String font) { sans = font; }
    @Override public synchronized String getSansSerifFontFamily() { return sans; }
    @Override public synchronized void setSerifFontFamily(String font) { serif = font; }
    @Override public synchronized String getSerifFontFamily() { return serif; }
    @Override public synchronized void setCursiveFontFamily(String font) { cursive = font; }
    @Override public synchronized String getCursiveFontFamily() { return cursive; }
    @Override public synchronized void setFantasyFontFamily(String font) { fantasy = font; }
    @Override public synchronized String getFantasyFontFamily() { return fantasy; }
    @Override public synchronized void setMinimumFontSize(int size) { minFont = size; }
    @Override public synchronized int getMinimumFontSize() { return minFont; }
    @Override public synchronized void setMinimumLogicalFontSize(int size) { minLogical = size; }
    @Override public synchronized int getMinimumLogicalFontSize() { return minLogical; }
    @Override public synchronized void setDefaultFontSize(int size) { defaultFont = size; }
    @Override public synchronized int getDefaultFontSize() { return defaultFont; }
    @Override public synchronized void setDefaultFixedFontSize(int size) { defaultFixed = size; }
    @Override public synchronized int getDefaultFixedFontSize() { return defaultFixed; }
    @Override public synchronized void setPluginsEnabled(boolean flag) { plugins = flag; }
    @Override public synchronized boolean getPluginsEnabled() { return plugins; }
    @Override public synchronized void setPluginState(PluginState state) { pluginState = state; }
    @Override public synchronized PluginState getPluginState() { return pluginState; }
    @Override public synchronized void setJavaScriptCanOpenWindowsAutomatically(boolean flag) { openWindows = flag; }
    @Override public synchronized boolean getJavaScriptCanOpenWindowsAutomatically() { return openWindows; }
    @Override public synchronized void setDefaultTextEncodingName(String encoding) { this.encoding = encoding; }
    @Override public synchronized String getDefaultTextEncodingName() { return encoding; }
    @Override public synchronized void setNeedInitialFocus(boolean flag) { needFocus = flag; }
    @Override public synchronized void setRenderPriority(RenderPriority priority) {}
    @Override public synchronized void setCacheMode(int mode) { cacheMode = mode; }
    @Override public synchronized int getCacheMode() { return cacheMode; }
    @Override public synchronized void setMixedContentMode(int mode) { mixedContent = mode; }
    @Override public synchronized int getMixedContentMode() { return mixedContent; }
    @Override public synchronized void setVideoOverlayForEmbeddedEncryptedVideoEnabled(boolean flag) { videoOverlay = flag; }
    @Override public synchronized boolean getVideoOverlayForEmbeddedEncryptedVideoEnabled() { return videoOverlay; }
    @Override public synchronized void setOffscreenPreRaster(boolean enabled) { offscreen = enabled; }
    @Override public synchronized boolean getOffscreenPreRaster() { return offscreen; }
    // Algorithmic darkening (WebSettings and AndroidX's WebSettingsCompat, SupportLib): kept and
    // reported; WebView2 has no switch for it (pages keep their own colour schemes).
    @Override public synchronized void setAlgorithmicDarkeningAllowed(boolean allow) { algorithmicDarkening = allow; }
    @Override public synchronized boolean isAlgorithmicDarkeningAllowed() { return algorithmicDarkening; }
    @Override public synchronized void setSafeBrowsingEnabled(boolean enabled) { safeBrowsing = enabled; }
    @Override public synchronized boolean getSafeBrowsingEnabled() { return safeBrowsing; }
    @Override public synchronized void setDisabledActionModeMenuItems(int menuItems) { disabledActionModes = menuItems; }
    @Override public synchronized int getDisabledActionModeMenuItems() { return disabledActionModes; }
    @Override public synchronized void setNavDump(boolean enabled) { navDump = enabled; }
    @Override public synchronized boolean getNavDump() { return navDump; }
}
