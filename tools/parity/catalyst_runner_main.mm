#import <UIKit/UIKit.h>

#include <cstdio>
#include <unistd.h>
#if TARGET_OS_MACCATALYST
#include <dlfcn.h>
#include <objc/message.h>
#endif

int natui_parity_runner_main(int argc, char** argv);

namespace
{
    int g_argc = 0;
    char** g_argv = nullptr;

#if TARGET_OS_MACCATALYST
    bool pin_catalyst_windows_to_retina_screen() noexcept
    {
        static const bool s_appkit_loaded = []() noexcept {
            return dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", RTLD_LAZY) != nullptr;
        }();
        (void)s_appkit_loaded;
        Class const ns_screen_cls = NSClassFromString(@"NSScreen");
        Class const ns_app_cls = NSClassFromString(@"NSApplication");
        if (ns_screen_cls == nil || ns_app_cls == nil)
        {
            return false;
        }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wcast-function-type"
#pragma clang diagnostic ignored "-Wcast-function-type-mismatch"
        NSArray* const screens =
            reinterpret_cast<NSArray* (*)(id, SEL)>(objc_msgSend)(ns_screen_cls, NSSelectorFromString(@"screens"));
        SEL const scale_sel = NSSelectorFromString(@"backingScaleFactor");
        SEL const vis_sel = NSSelectorFromString(@"visibleFrame");
        id retina_screen = nil;
        CGRect retina_vf = CGRectZero;
        for (id scr in screens)
        {
            if (scr == nil || ![scr respondsToSelector:scale_sel] || ![scr respondsToSelector:vis_sel])
            {
                continue;
            }
            const CGFloat sf = reinterpret_cast<CGFloat (*)(id, SEL)>(objc_msgSend)(scr, scale_sel);
            if (sf >= 2.0)
            {
                retina_screen = scr;
                retina_vf = reinterpret_cast<CGRect (*)(id, SEL)>(objc_msgSend)(scr, vis_sel);
                break;
            }
        }
        if (retina_screen == nil)
        {
            return false;
        }
        id const ns_app =
            reinterpret_cast<id (*)(id, SEL)>(objc_msgSend)(ns_app_cls, NSSelectorFromString(@"sharedApplication"));
        if (ns_app == nil)
        {
            return false;
        }
        NSArray* const windows =
            reinterpret_cast<NSArray* (*)(id, SEL)>(objc_msgSend)(ns_app, NSSelectorFromString(@"windows"));
        SEL const origin_sel = NSSelectorFromString(@"setFrameOrigin:");
        bool moved = false;
        for (id win in windows)
        {
            if (win == nil || ![win respondsToSelector:scale_sel] || ![win respondsToSelector:origin_sel])
            {
                continue;
            }
            const CGFloat sf = reinterpret_cast<CGFloat (*)(id, SEL)>(objc_msgSend)(win, scale_sel);
            if (sf < 2.0)
            {
                reinterpret_cast<void (*)(id, SEL, CGPoint)>(objc_msgSend)(
                    win, origin_sel, CGPointMake(retina_vf.origin.x + 20.0, retina_vf.origin.y + 20.0));
                moved = true;
            }
        }
#pragma clang diagnostic pop
        return moved;
    }
#endif
} // namespace

@interface NatuiParitySceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation NatuiParitySceneDelegate
- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions
{
    (void)session;
    (void)connectionOptions;
    if ([scene isKindOfClass:[UIWindowScene class]])
    {
        UIWindowScene* const ws = static_cast<UIWindowScene*>(scene);
#if TARGET_OS_MACCATALYST
        if (ws.sizeRestrictions != nil)
        {
            ws.sizeRestrictions.minimumSize = CGSizeMake(1024.0, 768.0);
        }
#endif
        UIWindow* const win = [[UIWindow alloc] initWithWindowScene:ws];
#if TARGET_OS_MACCATALYST
        win.frame = CGRectMake(0.0, 0.0, 1024.0, 768.0);
#else
        win.frame = ws.effectiveGeometry.coordinateSpace.bounds;
#endif
#if TARGET_OS_MACCATALYST
        if (@available(macCatalyst 17.0, *))
        {
            win.traitOverrides.displayScale = 2.0;
        }
#endif
        win.rootViewController = [[UIViewController alloc] init];
        self.window = win;
        [win makeKeyAndVisible];
#if TARGET_OS_MACCATALYST
        (void)pin_catalyst_windows_to_retina_screen();
#endif
    }
    static bool s_started = false;
    if (!s_started)
    {
        s_started = true;
        [NSTimer scheduledTimerWithTimeInterval:0.25
                                        repeats:NO
                                          block:^(NSTimer* timer) {
                                              (void)timer;
#if TARGET_OS_MACCATALYST
                                              if (pin_catalyst_windows_to_retina_screen())
                                              {
                                                  [[NSRunLoop currentRunLoop]
                                                      runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
                                              }
#endif
                                              const int rc = natui_parity_runner_main(g_argc, g_argv);
                                              std::fflush(stdout);
                                              std::fflush(stderr);
                                              _exit(rc);
                                          }];
    }
}
@end

@interface NatuiParityAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation NatuiParityAppDelegate
- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options
{
    (void)application;
    (void)options;
    UISceneConfiguration* const cfg =
        [[UISceneConfiguration alloc] initWithName:@"Default Configuration"
                                      sessionRole:connectingSceneSession.role];
    cfg.delegateClass = [NatuiParitySceneDelegate class];
    return cfg;
}
@end

int main(int argc, char** argv)
{
    g_argc = argc;
    g_argv = argv;
    @autoreleasepool
    {
#if TARGET_OS_MACCATALYST
        [[NSUserDefaults standardUserDefaults]
            setVolatileDomain:@{@"AppleShowScrollBars" : @"WhenScrolling"}
                      forName:NSArgumentDomain];
#endif
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([NatuiParityAppDelegate class]));
    }
}
