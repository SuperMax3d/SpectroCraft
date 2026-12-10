/**
 * SpectroCraft - keep the unit-test windows off the developer's screen (macOS).
 *
 * Many tests build real windows (MainWindow, floating panels, dialogs,
 * popup menus) and every ctest shard is a separate app process. On a
 * developer's Mac they used to flash on top of whatever the developer was
 * doing, and the app's Dock icons could take the keyboard focus.
 *
 * scHideTestWindowsMac() (called by scRunUnitTests, outside CI) makes
 * every window of the process fully transparent and transparent to the
 * mouse, and turns the process into an accessory app (no Dock icon, no
 * Cmd-Tab entry) that hands the focus back if it had taken it. Windows are
 * still created, shown, sized and ordered as before: only what the window
 * server draws on screen and its hit testing change, so component
 * geometry, isShowing() and snapshot rendering behave the same.
 *
 * Without the OS foreground, the few keyboard-focus checks that need it
 * skip themselves (scHasForegroundFocus). CI keeps real windows, and
 * SC_TEST_SHOW_WINDOWS=1 brings them back to watch a test run
 * (scHideTestWindows in tests/UnitTests.cpp).
 */

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

namespace
{
using SetAlphaFn   = void (*) (id, SEL, CGFloat);
using SetBoolFn    = void (*) (id, SEL, BOOL);
using OrderFn      = void (*) (id, SEL, id);
using OrderPlainFn = void (*) (id, SEL);
using OrderRelFn   = void (*) (id, SEL, NSWindowOrderingMode, NSInteger);

SetAlphaFn   origSetAlpha        = nullptr;
SetBoolFn    origSetIgnoresMouse = nullptr;
OrderFn      origOrderFront      = nullptr;
OrderFn      origMakeKeyAndFront = nullptr;
OrderPlainFn origOrderRegardless = nullptr;
OrderRelFn   origOrderRelative   = nullptr;

void hide (id window)
{
    origSetAlpha (window, @selector (setAlphaValue:), 0.0);
    origSetIgnoresMouse (window, @selector (setIgnoresMouseEvents:), YES);
}

void hiddenSetAlpha (id self, SEL sel, CGFloat)          { origSetAlpha (self, sel, 0.0); }
void hiddenSetIgnoresMouse (id self, SEL sel, BOOL)      { origSetIgnoresMouse (self, sel, YES); }
void hiddenOrderFront (id self, SEL sel, id sender)      { hide (self); origOrderFront (self, sel, sender); }
void hiddenMakeKeyAndFront (id self, SEL sel, id sender) { hide (self); origMakeKeyAndFront (self, sel, sender); }
void hiddenOrderRegardless (id self, SEL sel)            { hide (self); origOrderRegardless (self, sel); }

void hiddenOrderRelative (id self, SEL sel, NSWindowOrderingMode mode, NSInteger other)
{
    hide (self);
    origOrderRelative (self, sel, mode, other);
}

template <typename Fn>
void swap (SEL sel, Fn replacement, Fn& original)
{
    Method m = class_getInstanceMethod ([NSWindow class], sel);
    original = reinterpret_cast<Fn> (method_setImplementation (m, reinterpret_cast<IMP> (replacement)));
}
} // namespace

void scHideTestWindowsMac();   // called by scHideTestWindows (tests/UnitTests.cpp)

void scHideTestWindowsMac()
{
    static bool done = false;
    if (done)
        return;
    done = true;

    swap (@selector (setAlphaValue:),            &hiddenSetAlpha,        origSetAlpha);
    swap (@selector (setIgnoresMouseEvents:),    &hiddenSetIgnoresMouse, origSetIgnoresMouse);
    swap (@selector (orderFront:),               &hiddenOrderFront,      origOrderFront);
    swap (@selector (makeKeyAndOrderFront:),     &hiddenMakeKeyAndFront, origMakeKeyAndFront);
    swap (@selector (orderFrontRegardless),      &hiddenOrderRegardless, origOrderRegardless);
    swap (@selector (orderWindow:relativeTo:),   &hiddenOrderRelative,   origOrderRelative);

    // Windows created before this call (none today, but cheap to cover).
    for (NSWindow* w in [NSApp windows])
        hide (w);

    // No Dock icon or Cmd-Tab entry; give the focus back if launching the
    // app took it.
    if ([NSApp activationPolicy] == NSApplicationActivationPolicyRegular)
        [NSApp setActivationPolicy: NSApplicationActivationPolicyAccessory];
    if ([NSApp isActive])
        [NSApp deactivate];
}
