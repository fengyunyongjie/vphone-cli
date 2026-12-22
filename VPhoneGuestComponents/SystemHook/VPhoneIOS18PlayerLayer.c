#include <dlfcn.h>
#include <objc/runtime.h>

static id (*vpPlayerInit)(id, SEL);
static void (*vpPlayerSetOpacity)(id, SEL, float);
static float (*vpPlayerOpacity)(id, SEL);
static SEL vpOpacitySelector;
static SEL vpSetOpacitySelector;

// The fully opaque video presentation path can show black on the virtual
// display. Keep the layer's own animation machinery and all fractional values.
static void vpSetVideoOpacity(id layer, SEL command, float value) {
    vpPlayerSetOpacity(layer, command, value == 1.0f ? 0.99f : value);
}

static id vpInitVideoLayer(id layer, SEL command) {
    id result = vpPlayerInit(layer, command);
    if (result && vpPlayerOpacity(result, vpOpacitySelector) == 1.0f)
        vpPlayerSetOpacity(result, vpSetOpacitySelector, 0.99f);
    return result;
}

void vpConfigureIOS18PlayerLayer(void) {
    Class (*getClass)(const char *) = dlsym(RTLD_DEFAULT, "objc_getClass");
    SEL (*selector)(const char *) = dlsym(RTLD_DEFAULT, "sel_registerName");
    Method (*getMethod)(Class, SEL) = dlsym(RTLD_DEFAULT, "class_getInstanceMethod");
    IMP (*implementation)(Method) = dlsym(RTLD_DEFAULT, "method_getImplementation");
    const char *(*encoding)(Method) = dlsym(RTLD_DEFAULT, "method_getTypeEncoding");
    IMP (*replace)(Class, SEL, IMP, const char *) = dlsym(RTLD_DEFAULT, "class_replaceMethod");
    if (!getClass || !selector || !getMethod || !implementation || !encoding || !replace || vpPlayerInit)
        return;

    Class playerLayer = getClass("AVPlayerLayer");
    if (!playerLayer) return;
    SEL init = selector("init");
    vpOpacitySelector = selector("opacity");
    vpSetOpacitySelector = selector("setOpacity:");
    Method initializer = getMethod(playerLayer, init);
    Method getter = getMethod(playerLayer, vpOpacitySelector);
    Method setter = getMethod(playerLayer, vpSetOpacitySelector);
    if (!initializer || !getter || !setter) return;

    vpPlayerInit = (id (*)(id, SEL))implementation(initializer);
    vpPlayerOpacity = (float (*)(id, SEL))implementation(getter);
    vpPlayerSetOpacity = (void (*)(id, SEL, float))implementation(setter);
    // These methods can be inherited. Install overrides on AVPlayerLayer
    // itself so other CALayer subclasses keep their original implementations.
    replace(playerLayer, vpSetOpacitySelector, (IMP)vpSetVideoOpacity, encoding(setter));
    replace(playerLayer, init, (IMP)vpInitVideoLayer, encoding(initializer));
}
