// xptbrowser on macOS: the NSApplication Chromium needs. Chromium on the Mac checks that the app's NSApplication says whether
// it is in the middle of sending an event (its CrAppProtocol / CefAppProtocol); a plain NSApplication makes it stop. The app
// has no Dock icon and no menu (Info.plist: LSUIElement), and never shows a window: the pages are drawn off screen.
#import <Cocoa/Cocoa.h>

@protocol CrAppProtocol
- (BOOL)isHandlingSendEvent;
@end
@protocol CrAppControlProtocol <CrAppProtocol>
- (void)setHandlingSendEvent:(BOOL)handlingSendEvent;
@end
@protocol CefAppProtocol <CrAppControlProtocol>
@end

@interface XptbApplication : NSApplication <CefAppProtocol> {
    BOOL handlingSendEvent_;
}
@end

@implementation XptbApplication
- (BOOL)isHandlingSendEvent { return handlingSendEvent_; }
- (void)setHandlingSendEvent:(BOOL)handlingSendEvent { handlingSendEvent_ = handlingSendEvent; }
- (void)sendEvent:(NSEvent*)event {
    const BOOL was = handlingSendEvent_;
    handlingSendEvent_ = YES;
    [super sendEvent:event];
    handlingSendEvent_ = was;
}
@end

extern "C" void xptbMacInitApp() {
    @autoreleasepool {
        [XptbApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];   // (no Dock icon, never in front)
    }
}
