#include <stdbool.h>
#include <dlfcn.h>
#include <objc/objc.h>
#include <objc/runtime.h>

static void (*vpInitializeWebView)(id, SEL, id);
static void (*vpSetCanvasUsesAcceleratedDrawing)(id, bool);
static void *vpWebKitSend;
static SEL vpCanvasPreferencesSelector;
static SEL (*vpWebKitSelector)(const char *);
static Class vpStyleSheetClass;
static Class vpStrings;

// WebKit creates views on the main thread. Several views can share one
// controller, so reuse the immutable sheet and check membership on each load.
static void vpApplyInlineVideoStyle(id configuration) {
    static id sheet;
    id (*get)(id, SEL) = vpWebKitSend;
    id (*string)(id, SEL, const char *) = vpWebKitSend;
    id (*init)(id, SEL, id, BOOL) = vpWebKitSend;
    BOOL (*contains)(id, SEL, id) = vpWebKitSend;
    void (*add)(id, SEL, id) = vpWebKitSend;
    SEL (*sel)(const char *) = vpWebKitSelector;
    id controller = get(configuration, sel("userContentController"));
    if (!controller) return;
    if (!sheet) {
        // A normal user rule lets the page hide or fade its own videos.
        id css = string((id)vpStrings, sel("stringWithUTF8String:"), "video { opacity: 0.99; }");
        sheet = init(get((id)vpStyleSheetClass, sel("alloc")), sel("initWithSource:forMainFrameOnly:"), css, NO);
    }
    if (sheet && !contains(get(controller, sel("_userStyleSheets")), sel("containsObject:"), sheet))
        add(controller, sel("_addUserStyleSheet:"), sheet);
}

static void vpInitializeWebViewWithRenderingOptions(id view, SEL command, id configuration) {
    if (vpSetCanvasUsesAcceleratedDrawing) {
        id preferences = ((id (*)(id, SEL))vpWebKitSend)(configuration, vpCanvasPreferencesSelector);
        if (preferences) vpSetCanvasUsesAcceleratedDrawing(preferences, false);
    }
    if (vpStyleSheetClass) vpApplyInlineVideoStyle(configuration);
    vpInitializeWebView(view, command, configuration);
}

static void vpInstallRenderingOptions(Class (*getClass)(const char *), SEL (*selector)(const char *),
                                      void *send, bool softwareRendering, bool videoOpacity) {
    Method (*getMethod)(Class, SEL) = dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    IMP (*implementation)(Method) = dlsym(RTLD_DEFAULT, "method_getImplementation");
    IMP (*replace)(Method, IMP) = dlsym(RTLD_DEFAULT, "method_setImplementation");
    if (!getMethod || !implementation || !replace || vpInitializeWebView) return;

    Class webView = getClass("WKWebView");
    Class configuration = getClass("WKWebViewConfiguration");
    SEL initialize = selector("_initializeWithConfiguration:");
    if (!webView || !configuration) return;

    Method method = getMethod(webView, initialize);
    if (!method) return;

    // WebContent can still allocate accelerated buffers for larger canvases
    // when GPU-process canvas rendering is disabled.
    vpCanvasPreferencesSelector = selector("preferences");
    if (softwareRendering && getMethod(configuration, vpCanvasPreferencesSelector))
        vpSetCanvasUsesAcceleratedDrawing = dlsym(RTLD_DEFAULT, "WKPreferencesSetCanvasUsesAcceleratedDrawing");
    if (videoOpacity) {
        Class sheet = getClass("_WKUserStyleSheet");
        Class controller = getClass("WKUserContentController");
        vpStrings = getClass("NSString");
        if (sheet && controller && vpStrings &&
            getMethod(configuration, selector("userContentController")) &&
            getMethod(sheet, selector("initWithSource:forMainFrameOnly:")) &&
            getMethod(controller, selector("_userStyleSheets")) &&
            getMethod(controller, selector("_addUserStyleSheet:")))
            vpStyleSheetClass = sheet;
    }
    if (!vpSetCanvasUsesAcceleratedDrawing && !vpStyleSheetClass) return;
    vpWebKitSend = send;
    vpWebKitSelector = selector;
    vpInitializeWebView = (void (*)(id, SEL, id))implementation(method);
    replace(method, (IMP)vpInitializeWebViewWithRenderingOptions);
}

// SystemHook is loaded into daemons too. Use Safari's already loaded
// Objective-C runtime and Foundation classes without linking Foundation
// into every guest process.
void vpConfigureIOS18WebKit(bool softwareRendering, bool videoOpacity) {
    Class (*getClass)(const char *) = dlsym(RTLD_DEFAULT, "objc_getClass");
    SEL (*selector)(const char *) = dlsym(RTLD_DEFAULT, "sel_registerName");
    void *send = dlsym(RTLD_DEFAULT, "objc_msgSend");
    if (!getClass || !selector || !send) return;
    vpInstallRenderingOptions(getClass, selector, send, softwareRendering, videoOpacity);
    if (!softwareRendering) return;

    Class strings = getClass("NSString");
    Class numbers = getClass("NSNumber");
    Class userDefaults = getClass("NSUserDefaults");
    if (!strings || !numbers || !userDefaults) return;

    id (*get)(id, SEL) = send;
    id (*string)(id, SEL, const char *) = send;
    id (*number)(id, SEL, BOOL) = send;
    id (*getDomain)(id, SEL, id) = send;
    void (*set)(id, SEL, id, id) = send;

    id defaults = get((id)userDefaults, selector("standardUserDefaults"));
    SEL utf8 = selector("stringWithUTF8String:");
    id name = string((id)strings, utf8, "NSArgumentDomain");
    id existing = getDomain(defaults, selector("volatileDomainForName:"), name);
    id arguments = get(existing, selector("mutableCopy"));
    id off = number((id)numbers, selector("numberWithBool:"), NO);

    // iOS 18 WebKit can paint a page but fail to display its accelerated
    // backing stores on cloudOS 26.1. Select bitmap backing stores at launch.
    // Argument-domain values are process-local, even on a used Safari profile.
    set(arguments, selector("setObject:forKey:"), off,
        string((id)strings, utf8, "WebKitDebugAcceleratedDrawingEnabled"));
    // Safari reads this feature flag independently of GraphicsLayer drawing.
    // A GPU-backed 2D canvas can still be blank on an otherwise visible page.
    set(arguments, selector("setObject:forKey:"), off,
        string((id)strings, utf8, "WebKitExperimentalUseGPUProcessForCanvasRenderingEnabled"));
    set(defaults, selector("setVolatileDomain:forName:"), arguments, name);
    ((void (*)(id, SEL))send)(arguments, selector("release"));
}
