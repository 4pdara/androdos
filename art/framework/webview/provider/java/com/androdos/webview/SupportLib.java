// SPDX-License-Identifier: Apache-2.0
package com.androdos.webview;

import android.webkit.WebSettings;
import android.webkit.WebView;

import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;

/**
 * The provider's side of AndroidX WebKit's boundary (the "support library
 * glue" Chromium's WebView APK carries): androidx.webkit loads
 * {@code org.chromium.support_lib_glue.SupportLibReflectionUtil} from the
 * provider's class loader and reaches the provider through InvocationHandlers
 * that stand for the boundary interfaces of its own
 * {@code org.chromium.support_lib_boundary} package; each call arrives here by
 * method name. The provider lists the features it implements
 * ({@code getSupportedFeatures}): ALGORITHMIC_DARKENING
 * (WebSettingsCompat.setAlgorithmicDarkeningAllowed and
 * isAlgorithmicDarkeningAllowed, on this provider's {@link Settings}) and
 * DOCUMENT_START_SCRIPT (WebViewCompat.addDocumentStartJavaScript, which
 * Webmini requires). FOSS
 * Browser and Privacy Browser set it at start; without the glue AndroidX
 * threw UnsupportedOperationException (matrix run 49369399500). A feature
 * not listed is unsupported for AndroidX, as with an older WebView; a call
 * of the boundary this provider does not implement throws
 * UnsupportedOperationException.
 */
public final class SupportLib {
    private static final String[] FEATURES = {"ALGORITHMIC_DARKENING", "DOCUMENT_START_SCRIPT:1"};

    private SupportLib() {
    }

    /** WebViewProviderFactoryBoundaryInterface. */
    public static InvocationHandler factory() {
        return new Handler("WebViewProviderFactory") {
            @Override
            Object call(String name, Object[] args) {
                if ("getSupportedFeatures".equals(name)) {
                    return FEATURES.clone();
                }
                if ("getWebkitToCompatConverter".equals(name)) {
                    return converter();
                }
                if ("createWebView".equals(name) && args != null && args.length == 1 && args[0] instanceof WebView) {
                    return webView((WebView) args[0]);
                }
                return unsupported(name);
            }
        };
    }

    /** WebViewProviderBoundaryInterface over one WebView. */
    static InvocationHandler webView(final WebView webView) {
        return new Handler("WebViewProvider") {
            @Override
            Object call(String name, Object[] args) {
                if ("addDocumentStartJavaScript".equals(name) && args != null && args.length == 2
                        && webView.getWebViewProvider() instanceof View2) {
                    return scriptHandler(((View2) webView.getWebViewProvider())
                            .addDocumentStartScript((String) args[0], (String[]) args[1]));
                }
                return unsupported(name);
            }
        };
    }

    /** ScriptHandlerBoundaryInterface: takes a document-start script away. */
    static InvocationHandler scriptHandler(final Runnable remove) {
        return new Handler("ScriptHandler") {
            @Override
            Object call(String name, Object[] args) {
                if ("remove".equals(name)) {
                    remove.run();
                    return null;
                }
                return unsupported(name);
            }
        };
    }

    /** WebkitToCompatConverterBoundaryInterface: the provider's objects behind framework ones. */
    static InvocationHandler converter() {
        return new Handler("WebkitToCompatConverter") {
            @Override
            Object call(String name, Object[] args) {
                if ("convertSettings".equals(name) && args != null && args.length == 1 && args[0] instanceof Settings) {
                    return settings((Settings) args[0]);
                }
                return unsupported(name);
            }
        };
    }

    /** WebSettingsBoundaryInterface over one WebView's settings. */
    static InvocationHandler settings(final WebSettings settings) {
        return new Handler("WebSettings") {
            @Override
            Object call(String name, Object[] args) {
                if ("setAlgorithmicDarkeningAllowed".equals(name) && args != null && args.length == 1) {
                    settings.setAlgorithmicDarkeningAllowed((Boolean) args[0]);
                    return null;
                }
                if ("isAlgorithmicDarkeningAllowed".equals(name)) {
                    return settings.isAlgorithmicDarkeningAllowed();
                }
                return unsupported(name);
            }
        };
    }

    /** One boundary object: Object's own methods, then the interface's by name. */
    private abstract static class Handler implements InvocationHandler {
        private final String boundary;

        Handler(String boundary) {
            this.boundary = boundary;
        }

        abstract Object call(String name, Object[] args);

        Object unsupported(String name) {
            throw new UnsupportedOperationException("AndroDos WebView provider: " + boundary + "." + name + " is not implemented");
        }

        @Override
        public Object invoke(Object proxy, Method method, Object[] args) {
            String name = method.getName();
            if (method.getDeclaringClass() == Object.class) {
                if ("equals".equals(name)) {
                    return proxy == args[0];
                }
                if ("hashCode".equals(name)) {
                    return System.identityHashCode(proxy);
                }
                return "AndroDos " + boundary + " boundary";
            }
            return call(name, args);
        }
    }
}
