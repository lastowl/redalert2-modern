// SPDX-License-Identifier: GPL-3.0-or-later
// macOS and iOS implementations of the host's operating-system services
// (host_os.hpp). The only host file with Apple-only calls (Scout1247; the port's
// counterpart is port/src/os_apple.cpp). Objective-C++ with ARC; no SDL and no
// Win32 port headers here (both define BOOL).
#include "host_os.hpp"
// Both games in one executable (ra2yr-one; native/yr/README.md "iOS in one executable"): one copy
// of this file, the thin host's (lane Y9; Objective-C class names are global in the runtime, so a
// copy per engine would collide), which both engines call. What it keeps across a swap (the
// toolbar on the shared window, the audio-interruption observer) calls the engine that made it
// last: each engine's toolbar_create, skip_button_create, keys_button_create and
// watch_audio_interruptions rebind the callbacks to its own.

#include <atomic>
#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>
#include <unistd.h>
#include <limits.h>

#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#include <mach-o/dyld.h>
#elif TARGET_OS_IOS
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <AVFAudio/AVFAudio.h>
#include <mach/mach.h>
#include <stdio.h>
#endif

namespace hostos {

bool fault_pc(void *context, uintptr_t *pc)
{
    if (!context) return false;
#if defined(__arm64__)
    *pc = (uintptr_t)((ucontext_t *)context)->uc_mcontext->__ss.__pc;
    return true;
#elif defined(__x86_64__)
    *pc = (uintptr_t)((ucontext_t *)context)->uc_mcontext->__ss.__rip;
    return true;
#else
    return false;
#endif
}

void exclude_from_backup(const char *path)
{
#if TARGET_OS_IOS
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        NSError *error = nil;
        if (![url setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:&error])
            NSLog(@"host: cannot exclude %s from backups: %@", path, error);
    }
#else
    (void)path;
#endif
}

#if TARGET_OS_OSX
// ---- macOS -----------------------------------------------------------------

std::string executable_path()
{
    char buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return "";
    char real[PATH_MAX];
    return realpath(buf, real) ? real : buf;
}
// Launched as RA2.app's executable (Contents/MacOS/).
bool launched_as_app() { return executable_path().find(".app/Contents/MacOS/") != std::string::npos; }

// $HOME, not NSHomeDirectory: test runs give each launch its own HOME
// (packaging/README.md "For testing").
static std::string home()
{
    const char *h = getenv("HOME");
    return h && *h ? h : "/tmp";
}
std::string settings_dir() { return home() + "/Library/Application Support/RA2Native"; }
std::string game_write_dir() { return settings_dir() + "/Game"; }
std::string log_dir() { return home() + "/Library/Logs/RA2Native"; }

// A fresh process (a signal handler cannot run Cocoa): fork and exec this
// executable as the crash dialog.
bool start_crash_report(const char *self, const char *log)
{
    pid_t child = fork();
    if (child == 0) {
        execl(self, self, "--crash-report", log && *log ? log : "-", (char *)nullptr);
        _exit(1);
    }
    return child > 0;
}
bool crash_report_at_next_start() { return false; }
bool relaunch(const char *self, const std::vector<std::string> &args)
{
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(self));
    for (const std::string &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    char after[32];
    snprintf(after, sizeof after, "--after-pid=%ld", (long)getpid());
    argv.insert(argv.begin() + 1, after);
    pid_t child = fork();
    if (child == 0) {
        setsid();       // not ended with this process's session
        execv(self, argv.data());
        _exit(1);
    }
    return child > 0;
}
bool relaunch_supported() { return true; }
void wait_for_process(long pid)
{
    for (int i = 0; i < 200 && pid > 0 && (kill((pid_t)pid, 0) == 0 || errno == EPERM); ++i) usleep(50000);
}

void reveal_file(const char *path)
{
    @autoreleasepool {
        NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
        [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[url]];
    }
}

// RA2_NATIVE_NSEVENT_KEYS (test scaffolding, Scout1223): AppKit events posted into
// the application's own queue take the real keyboard's and mouse's path
// (NSApplication sendEvent, SDL's key handling and text input) without the
// Accessibility permission that posting system-wide events needs.
bool post_system_click(void *native_window, double x, double y)
{
    NSWindow *window = (__bridge NSWindow *)native_window;
    if (!window) return false;
    // Window coordinates: the origin at the bottom left of the content.
    NSPoint at = NSMakePoint(x, window.contentView.frame.size.height - y);
    static const NSEventType types[3] = {NSEventTypeMouseMoved, NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp};
    for (int step = 0; step < 3; ++step) {
        NSEvent *ev = [NSEvent mouseEventWithType:types[step] location:at modifierFlags:0 timestamp:0
                                     windowNumber:window.windowNumber context:nil eventNumber:0
                                       clickCount:step ? 1 : 0 pressure:step == 1 ? 1.0f : 0.0f];
        if (ev) [NSApp postEvent:ev atStart:NO];
    }
    return true;
}

bool post_system_keys(void *native_window, const char *text)
{
    NSWindow *window = (__bridge NSWindow *)native_window;
    if (!window) return false;
    static const char letters[] = "asdfhgzxcv?bqweryt";   // macOS virtual key codes 0-17
    for (const char *p = text; *p; ++p) {
        char c = *p;
        unsigned short code = 0;
        char chars[2] = {c, 0};
        if (c == '<') { code = 51; chars[0] = 0x7F; }
        else if (c == '|') { code = 36; chars[0] = '\r'; }   // Return (Scout1231: the in-game chat line)
        else if (const char *at = strchr(letters, c)) code = (unsigned short)(at - letters);
        else continue;
        NSString *str = [NSString stringWithUTF8String:chars];
        for (int up = 0; up < 2; ++up) {
            NSEvent *ev = [NSEvent keyEventWithType:up ? NSEventTypeKeyUp : NSEventTypeKeyDown location:NSMakePoint(10, 10)
                                      modifierFlags:0 timestamp:0 windowNumber:window.windowNumber context:nil
                                         characters:str charactersIgnoringModifiers:str isARepeat:NO keyCode:code];
            if (ev) [NSApp postEvent:ev atStart:NO];
        }
    }
    return true;
}

bool pick_import_folder(void *, void (*)(void *, const char *), void *) { return false; }
bool pick_mod_source(void *, void (*)(void *, const char *), void *) { return false; }
bool imports_game_files() { return false; }
bool usable_rect(void *, Rect *) { return false; }
void watch_audio_interruptions(void (*)(bool)) {}
std::string device_report() { return ""; }
bool toolbar_create(void *, ToolbarItem const *, int, void (*)(int)) { return false; }
void toolbar_set(int, bool, const char *) {}
void toolbar_place(Rect) {}
bool toolbar_hit(double, double) { return false; }
void toolbar_show(bool) {}
void skip_button_create(void *, void (*)()) {}
void pencil_squeeze_watch(void *, void (*)(int, bool, double, double)) {}
void skip_button_show(bool) {}
void keys_button_create(void *, void (*)()) {}
void keys_button_show(bool) {}
void keys_button_set(bool) {}
void keys_button_place(Rect) {}
void haptic(Haptic) {}
bool app_active() { return false; }
bool background_task_begin(const char *) { return false; }
void background_task_end() {}
bool background_task_expired() { return false; }
double background_time_remaining() { return -1; }

#elif TARGET_OS_IOS
// ---- iOS -------------------------------------------------------------------

std::string executable_path()
{
    @autoreleasepool {
        NSString *path = NSBundle.mainBundle.executablePath;
        return path ? path.UTF8String : "";
    }
}
bool launched_as_app() { return true; }

static std::string user_dir(NSSearchPathDirectory which, const char *below)
{
    @autoreleasepool {
        NSString *base = NSSearchPathForDirectoriesInDomains(which, NSUserDomainMask, YES).firstObject;
        std::string path = base ? base.UTF8String : (std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/Library");
        return below && *below ? path + "/" + below : path;
    }
}
std::string settings_dir() { return user_dir(NSApplicationSupportDirectory, "RA2Native"); }
std::string game_write_dir() { return user_dir(NSDocumentDirectory, "Game"); }
std::string log_dir() { return user_dir(NSLibraryDirectory, "Logs/RA2Native"); }

// No other processes on iOS: the next start shows the report.
bool start_crash_report(const char *, const char *) { return false; }
bool crash_report_at_next_start() { return true; }
bool relaunch(const char *, const std::vector<std::string> &) { return false; }
void wait_for_process(long) {}
bool relaunch_supported() { return false; }
void reveal_file(const char *) {}

bool post_system_click(void *, double, double) { return false; }
bool post_system_keys(void *, const char *) { return false; }
bool imports_game_files() { return true; }

}  // namespace hostos

@interface RA2ImportPicker : NSObject <UIDocumentPickerDelegate>
@property(nonatomic, strong) UIDocumentPickerViewController *controller;
@property(nonatomic) void (*done)(void *, const char *);
@property(nonatomic) void *user;
@end

namespace {
RA2ImportPicker *active_picker = nil;
}

@implementation RA2ImportPicker
- (void)finish:(const char *)path
{
    RA2ImportPicker *keep = self;
    active_picker = nil;
    if (keep.done) keep.done(keep.user, path ? path : "");
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller
{
    [self finish:nullptr];
}
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls
{
    NSURL *url = urls.firstObject;
    if (!url) { [self finish:nullptr]; return; }
    // The chosen folder is readable inside its security scope and the file
    // provider's read coordination: the callback copies it before both end.
    BOOL scoped = [url startAccessingSecurityScopedResource];
    NSFileCoordinator *coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
    NSError *error = nil;
    __block bool called = false;
    [coordinator coordinateReadingItemAtURL:url options:0 error:&error byAccessor:^(NSURL *readable) {
        called = true;
        [self finish:readable.path.UTF8String];
    }];
    if (!called) {
        NSLog(@"host: import folder not readable: %@", error);
        [self finish:nullptr];
    }
    if (scoped) [url stopAccessingSecurityScopedResource];
}
@end

namespace hostos {

// The whole window (lane C13, user: no black bars in play, like an iPad port's widescreen
// viewport). The iPhone Duo has no camera cutout and no home indicator; the Simulator's profile
// reports safe-area insets (about 85 points on one side, 34 at the bottom) and reserved regions
// the device does not have, and the device cannot be told apart from it here, so neither is
// used: the game's picture and resolution take every edge, and the touch controls keep a small
// fixed margin from the window's edges (host.cpp). The insets and regions are logged when they
// change. (Scout1248 had used the largest rectangle clear of both.)
bool usable_rect(void *native_window, Rect *out)
{
    UIWindow *window = (__bridge UIWindow *)native_window;
    UIView *view = window.rootViewController.view;
    if (!view) return false;
    UIEdgeInsets in = view.safeAreaInsets;
    int regions = 0;
    if (@available(iOS 27.1, *)) {
        for (UIViewReservedRegionKind *kind in @[[UIViewReservedRegionKind occlusionRegionKind], [UIViewReservedRegionKind divisionRegionKind]])
            for (UIViewReservedRegion *region in [view reservedRegionsOfKind:kind])
                if (region.active) ++regions;
    }
    static UIEdgeInsets logged = {-1, -1, -1, -1};
    static int logged_regions = -1;
    if (!UIEdgeInsetsEqualToEdgeInsets(in, logged) || regions != logged_regions) {
        logged = in;
        logged_regions = regions;
        fprintf(stderr, "host: safe-area insets %.0f/%.0f/%.0f/%.0f (top/left/bottom/right), %d reserved region(s): not used, the whole window is the game's\n",
                in.top, in.left, in.bottom, in.right, regions);
    }
    CGRect in_window = [view convertRect:view.bounds toView:nil];
    *out = Rect{in_window.origin.x, in_window.origin.y, in_window.size.width, in_window.size.height};
    return true;
}

std::string device_report()
{
    task_vm_info_data_t info = {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    unsigned long long footprint = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS ? info.phys_footprint : 0;
    const char *thermal = "unknown";
    switch (NSProcessInfo.processInfo.thermalState) {
    case NSProcessInfoThermalStateNominal: thermal = "nominal"; break;
    case NSProcessInfoThermalStateFair: thermal = "fair"; break;
    case NSProcessInfoThermalStateSerious: thermal = "serious"; break;
    case NSProcessInfoThermalStateCritical: thermal = "critical"; break;
    }
    char text[96];
    snprintf(text, sizeof text, "memory %llu MB, thermal %s", footprint >> 20, thermal);
    return text;
}

void watch_audio_interruptions(void (*callback)(bool))
{
    static id observer = nil;
    static void (*current)(bool) = nullptr;
    if (!callback) return;
    current = callback;     // the engine running now (the one-game app: rebound at each start)
    if (observer) return;
    observer = [NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionInterruptionNotification object:nil
                                                                 queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
        NSUInteger type = [note.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
        if (current) current(type == AVAudioSessionInterruptionTypeBegan);
    }];
}

}  // namespace hostos

// ---- the touch controls' toolbar (Scout1249) --------------------------------
// A view whose own empty area passes touches to the game below.
@interface RA2PassView : UIView
@end
@implementation RA2PassView
- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event
{
    UIView *hit = [super hitTest:point withEvent:event];
    return hit == self ? nil : hit;
}
@end

@interface RA2Toolbar : NSObject
@property(nonatomic, strong) UIView *holder;               // follows the usable area's top left
@property(nonatomic, strong) UIVisualEffectView *more;     // the "…" button's glass circle
@property(nonatomic, strong) UIVisualEffectView *pill;     // the items' glass capsule
@property(nonatomic, strong) NSMutableArray<UIButton *> *buttons;
@property(nonatomic) BOOL open;
@property(nonatomic) void (*tapped)(int);
@property(nonatomic, strong) UIVisualEffectView *skip;      // the Skip button over a cutscene
@property(nonatomic) void (*skipTapped)();
@property(nonatomic, strong) UIVisualEffectView *keys;      // the Keys button in the menus (lane C10)
@property(nonatomic) void (*keysTapped)();
@property(nonatomic) CGRect usable;                          // the usable area, window points
@end

namespace {
RA2Toolbar *toolbar = nil;
const CGFloat kBar = 48, kGap = 8, kItem = 46;   // eight items fit beside the Skip or Keys button on the Duo
UIColor *text_colour() { return [UIColor colorWithWhite:0.95 alpha:1]; }
UIColor *accent_colour() { return [UIColor colorWithRed:0xF5 / 255.0 green:0x9E / 255.0 blue:0x8B / 255.0 alpha:1]; }
// Dark glass, as duo-vnc's toolbar (a blur before iOS 26).
UIVisualEffectView *glass_view(BOOL capsule)
{
    UIVisualEffectView *v = [[UIVisualEffectView alloc] initWithEffect:nil];
    if (@available(iOS 26.0, *)) {
        UIGlassEffect *effect = [UIGlassEffect effectWithStyle:UIGlassEffectStyleRegular];
        // Not interactive (Scout1274; user report: on the Duo the "…" button sometimes stayed
        // pressed, grey, and the toolbar did not open): interactive glass tracks touches with
        // its own recognizer, which can take the touch from the button inside it (no touch up
        // inside) and leave its pressed look on. The buttons highlight themselves.
        effect.interactive = NO;
        v.effect = effect;
        v.cornerConfiguration = [UICornerConfiguration capsuleConfiguration];
    } else {
        v.effect = [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemUltraThinMaterialDark];
        v.layer.cornerRadius = kBar / 2;
        v.clipsToBounds = YES;
    }
    (void)capsule;
    v.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    return v;
}
}  // namespace

@implementation RA2Toolbar
// The items in as many rows as the usable width needs (the fourteen items are wider than the Duo's
// inner display, about 594 points): the capsule grows down a row at a time beside the "…" button.
- (void)layoutItemsForWidth:(CGFloat)width
{
    int count = (int)self.buttons.count;
    if (count == 0) return;
    int per_row = (int)floor((width - 16 - kBar - kGap - 16) / kItem);
    per_row = per_row < 1 ? 1 : per_row > count ? count : per_row;
    int rows = (count + per_row - 1) / per_row;
    CGFloat row = kBar - 4;
    for (int i = 0; i < count; ++i)
        self.buttons[i].frame = CGRectMake(8 + (i % per_row) * kItem, 2 + (i / per_row) * row, kItem, row);
    CGFloat w = per_row * kItem + 16, h = rows * row + 4;
    // bounds and centre, not frame: the capsule may be mid-way through its open or close transform.
    self.pill.bounds = CGRectMake(0, 0, w, h);
    self.pill.center = CGPointMake(kBar + kGap + w / 2, h / 2);
    CGRect f = self.holder.frame;
    f.size = CGSizeMake(kBar + kGap + w, h > kBar ? h : kBar);
    self.holder.frame = f;
}
- (void)toggleOpen
{
    self.open = !self.open;
    fprintf(stderr, "host: toolbar %s\n", self.open ? "opened" : "closed");
    if (self.open) self.pill.hidden = NO;
    [UIView animateWithDuration:0.25 delay:0 usingSpringWithDamping:0.85 initialSpringVelocity:0 options:0 animations:^{
        self.pill.alpha = self.open ? 1 : 0;
        self.pill.transform = self.open ? CGAffineTransformIdentity : CGAffineTransformMakeTranslation(-self.pill.bounds.size.width / 2, 0);
    } completion:^(BOOL) { if (!self.open) self.pill.hidden = YES; }];
}
- (void)itemTapped:(UIButton *)button
{
    if (self.tapped) self.tapped((int)button.tag);
}
- (void)skipPressed
{
    if (self.skipTapped) self.skipTapped();
}
- (void)keysPressed
{
    if (self.keysTapped) self.keysTapped();
}
@end

// Apple Pencil Pro squeezes (hostos::pencil_squeeze_watch): each phase to the host, with the hover
// point while the pencil is over the screen.
@interface RA2PencilWatch : NSObject <UIPencilInteractionDelegate>
@property(nonatomic) void (*squeezed)(int, bool, double, double);
@property(nonatomic, strong) UIPencilInteraction *interaction API_AVAILABLE(ios(12.1));
@end
@implementation RA2PencilWatch
- (void)pencilInteraction:(UIPencilInteraction *)interaction didReceiveSqueeze:(UIPencilInteractionSqueeze *)squeeze API_AVAILABLE(ios(17.5))
{
    if (!self.squeezed) return;
    int phase = squeeze.phase == UIPencilInteractionPhaseBegan ? 0 : squeeze.phase == UIPencilInteractionPhaseChanged ? 1 :
                squeeze.phase == UIPencilInteractionPhaseEnded ? 2 : 3;
    UIPencilHoverPose *pose = squeeze.hoverPose;
    CGPoint p = pose ? pose.location : CGPointZero;
    self.squeezed(phase, pose != nil, p.x, p.y);
}
@end
static RA2PencilWatch *pencil_watch = nil;

namespace hostos {

void pencil_squeeze_watch(void *native_window, void (*squeezed)(int, bool, double, double))
{
    if (pencil_watch) { pencil_watch.squeezed = squeezed; return; }     // a later engine's
    if (@available(iOS 17.5, *)) {
        UIWindow *window = (__bridge UIWindow *)native_window;
        UIView *view = window.rootViewController.view;
        if (!view) return;
        pencil_watch = [RA2PencilWatch new];
        pencil_watch.squeezed = squeezed;
        pencil_watch.interaction = [[UIPencilInteraction alloc] initWithDelegate:pencil_watch];
        [view addInteraction:pencil_watch.interaction];
    }
}

bool toolbar_create(void *native_window, ToolbarItem const *items, int count, void (*tapped)(int))
{
    UIWindow *window = (__bridge UIWindow *)native_window;
    UIView *view = window.rootViewController.view;
    if (toolbar) {
        // Made by an engine before (the one-game app after a swap): this engine's taps now, the
        // items' titles and states its own (it sets them next).
        toolbar.tapped = tapped;
        for (int i = 0; i < count && i < (int)toolbar.buttons.count; ++i) toolbar_set(i, false, items[i].title);
        return true;
    }
    if (!view) return false;
    RA2Toolbar *t = [RA2Toolbar new];
    t.tapped = tapped;
    t.buttons = [NSMutableArray array];
    t.holder = [[RA2PassView alloc] initWithFrame:CGRectMake(0, 0, kBar + kGap + count * kItem + 16, kBar)];
    t.holder.backgroundColor = UIColor.clearColor;
    // The holder lets touches between its controls reach the game.
    t.holder.userInteractionEnabled = YES;
    t.more = glass_view(YES);
    t.more.frame = CGRectMake(0, 0, kBar, kBar);
    UIButton *more = [UIButton buttonWithType:UIButtonTypeSystem];
    more.frame = t.more.contentView.bounds;
    more.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [more setImage:[UIImage systemImageNamed:@"ellipsis"] forState:UIControlStateNormal];
    more.tintColor = text_colour();
    more.accessibilityLabel = @"Controls";
    [more addTarget:t action:@selector(toggleOpen) forControlEvents:UIControlEventTouchUpInside];
    [t.more.contentView addSubview:more];
    [t.holder addSubview:t.more];
    t.pill = glass_view(YES);
    t.pill.frame = CGRectMake(kBar + kGap, 0, count * kItem + 16, kBar);
    for (int i = 0; i < count; ++i) {
        UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
        UIButtonConfiguration *c = [UIButtonConfiguration plainButtonConfiguration];
        c.image = [UIImage systemImageNamed:[NSString stringWithUTF8String:items[i].symbol]];
        c.preferredSymbolConfigurationForImage = [UIImageSymbolConfiguration configurationWithPointSize:15 weight:UIImageSymbolWeightSemibold];
        c.title = [NSString stringWithUTF8String:items[i].title];
        c.imagePlacement = NSDirectionalRectEdgeTop;
        c.imagePadding = 2;
        c.contentInsets = NSDirectionalEdgeInsetsMake(2, 2, 2, 2);
        c.titleTextAttributesTransformer = ^NSDictionary *(NSDictionary *in) {
            NSMutableDictionary *out = [in mutableCopy];
            out[NSFontAttributeName] = [UIFont systemFontOfSize:10 weight:UIFontWeightSemibold];
            return out;
        };
        b.configuration = c;
        b.tintColor = text_colour();
        b.tag = i;
        b.frame = CGRectMake(8 + i * kItem, 2, kItem, kBar - 4);
        b.accessibilityLabel = c.title;
        [b addTarget:t action:@selector(itemTapped:) forControlEvents:UIControlEventTouchUpInside];
        [t.pill.contentView addSubview:b];
        [t.buttons addObject:b];
    }
    [t.holder addSubview:t.pill];
    [t layoutItemsForWidth:view.bounds.size.width];
    t.pill.hidden = YES;
    t.pill.alpha = 0;
    t.open = NO;
    [view addSubview:t.holder];
    toolbar = t;
    // Tests: the toolbar's own actions at given times (host_os.hpp).
    if (const char *taps = getenv("RA2_NATIVE_TOOLBAR_TAPS")) {
        for (NSString *entry in [[NSString stringWithUTF8String:taps] componentsSeparatedByString:@";"]) {
            NSArray<NSString *> *parts = [entry componentsSeparatedByString:@":"];
            if (parts.count != 2) continue;
            double ms = parts[0].doubleValue;
            int item = parts[1].intValue;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(ms * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
                if (!toolbar) return;
                fprintf(stderr, "host: toolbar test tap %d\n", item);
                UIButton *b = nil;
                if (item == -2) {
                    // A hidden Skip button cannot be touched: the test tap does nothing then.
                    if (!toolbar.skip || toolbar.skip.hidden) { fprintf(stderr, "host: toolbar test tap -2: skip button hidden\n"); return; }
                    for (UIView *sub in toolbar.skip.contentView.subviews)
                        if ([sub isKindOfClass:UIButton.class]) b = (UIButton *)sub;
                } else if (item == -3) {
                    if (!toolbar.keys || toolbar.keys.hidden) { fprintf(stderr, "host: toolbar test tap -3: keys button hidden\n"); return; }
                    for (UIView *sub in toolbar.keys.contentView.subviews)
                        if ([sub isKindOfClass:UIButton.class]) b = (UIButton *)sub;
                } else if (item < 0) {
                    if (toolbar.holder.hidden) { fprintf(stderr, "host: toolbar test tap -1: toolbar hidden\n"); return; }
                    for (UIView *sub in toolbar.more.contentView.subviews)
                        if ([sub isKindOfClass:UIButton.class]) b = (UIButton *)sub;
                } else if (item < (int)toolbar.buttons.count) {
                    if (toolbar.holder.hidden) { fprintf(stderr, "host: toolbar test tap %d: toolbar hidden\n", item); return; }
                    b = toolbar.buttons[item];
                }
                [b sendActionsForControlEvents:UIControlEventTouchUpInside];
            });
        }
    }
    return true;
}


void toolbar_set(int index, bool on, const char *title)
{
    if (!toolbar || index < 0 || index >= (int)toolbar.buttons.count) return;
    UIButton *b = toolbar.buttons[index];
    UIButtonConfiguration *c = b.configuration;
    if (title) c.title = [NSString stringWithUTF8String:title];
    c.baseForegroundColor = on ? accent_colour() : text_colour();
    c.background.backgroundColor = on ? [accent_colour() colorWithAlphaComponent:0.22] : UIColor.clearColor;
    c.background.cornerRadius = 10;
    b.configuration = c;
    b.accessibilityValue = on ? @"on" : @"off";
}

void toolbar_place(Rect usable)
{
    if (!toolbar) return;
    UIView *view = toolbar.holder.superview;
    CGRect in_view = view ? [view convertRect:CGRectMake(usable.x, usable.y, usable.w, usable.h) fromView:nil] : CGRectZero;
    toolbar.usable = in_view;
    [toolbar layoutItemsForWidth:in_view.size.width];
    CGRect f = toolbar.holder.frame;
    f.origin = CGPointMake(in_view.origin.x + 8, in_view.origin.y + 8);
    toolbar.holder.frame = f;
    for (UIView *corner in @[toolbar.skip ?: NSNull.null]) {
        if (![corner isKindOfClass:UIView.class]) continue;
        CGRect k = corner.frame;
        k.origin = CGPointMake(CGRectGetMaxX(in_view) - k.size.width - 8, in_view.origin.y + 8);
        corner.frame = k;
    }
}

bool toolbar_hit(double x, double y)
{
    if (!toolbar) return false;
    CGPoint p = CGPointMake(x, y);
    // The holder's hit test answers nil between its controls (RA2PassView) and for the
    // hidden capsule; the Skip and Keys buttons sit in the top right corner.
    UIView *holder = toolbar.holder;
    if (!holder.hidden && [holder hitTest:[holder convertPoint:p fromView:nil] withEvent:nil]) return true;
    for (UIView *corner in @[toolbar.skip ?: NSNull.null, toolbar.keys ?: NSNull.null])
        if ([corner isKindOfClass:UIView.class] && !corner.hidden && corner.alpha > 0
            && [corner hitTest:[corner convertPoint:p fromView:nil] withEvent:nil] != nil)
            return true;
    return false;
}

// A glass capsule with one button at the usable area's top right (Skip, Keys), hidden until
// shown (corner_show).
const CGFloat kCornerWidth = 96;
UIVisualEffectView *corner_button(NSString *symbol, NSString *title, NSString *label, SEL action, NSDirectionalRectEdge image_edge)
{
    UIView *view = toolbar.holder.superview;
    UIVisualEffectView *v = glass_view(YES);
    v.frame = CGRectMake(0, 0, kCornerWidth, kBar);
    UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];
    UIButtonConfiguration *c = [UIButtonConfiguration plainButtonConfiguration];
    c.image = [UIImage systemImageNamed:symbol];
    c.preferredSymbolConfigurationForImage = [UIImageSymbolConfiguration configurationWithPointSize:14 weight:UIImageSymbolWeightSemibold];
    c.title = title;
    c.imagePlacement = image_edge;
    c.imagePadding = 6;
    c.titleTextAttributesTransformer = ^NSDictionary *(NSDictionary *in) {
        NSMutableDictionary *out = [in mutableCopy];
        out[NSFontAttributeName] = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold];
        return out;
    };
    b.configuration = c;
    b.tintColor = text_colour();
    b.frame = v.contentView.bounds;
    b.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    b.accessibilityLabel = label;
    [b addTarget:toolbar action:action forControlEvents:UIControlEventTouchUpInside];
    [v.contentView addSubview:b];
    v.hidden = YES;
    v.alpha = 0;
    [view addSubview:v];
    CGRect u = toolbar.usable;
    if (!CGRectIsEmpty(u)) v.frame = CGRectMake(CGRectGetMaxX(u) - kCornerWidth - 8, u.origin.y + 8, kCornerWidth, kBar);
    return v;
}
// Shown or hidden with a short fade (hidden once faded, so it takes no touches).
void fade_show(UIView *v, bool show)
{
    if (!v) return;
    [v.superview bringSubviewToFront:v];
    if (show) v.hidden = NO;
    [UIView animateWithDuration:0.2 animations:^{ v.alpha = show ? 1 : 0; }
                     completion:^(BOOL) { if (!show && v.alpha == 0) v.hidden = YES; }];
}

void skip_button_create(void *, void (*tapped)())
{
    if (toolbar && toolbar.skip) toolbar.skipTapped = tapped;     // a later engine's
    if (!toolbar || toolbar.skip) return;
    toolbar.skip = corner_button(@"forward.end.fill", @"Skip", @"Skip movie", @selector(skipPressed), NSDirectionalRectEdgeTrailing);
    toolbar.skipTapped = tapped;
}

void skip_button_show(bool show)
{
    if (toolbar) fade_show(toolbar.skip, show);
}

void keys_button_create(void *, void (*tapped)())
{
    if (toolbar && toolbar.keys) toolbar.keysTapped = tapped;     // a later engine's
    if (!toolbar || toolbar.keys) return;
    toolbar.keys = corner_button(@"keyboard", @"Keys", @"Keyboard", @selector(keysPressed), NSDirectionalRectEdgeLeading);
    toolbar.keysTapped = tapped;
}

void keys_button_show(bool show)
{
    if (toolbar) fade_show(toolbar.keys, show);
}

void haptic(Haptic kind)
{
    // On the main thread (the touch and toolbar code runs on SDL's, which is the main thread on iOS).
    static UIImpactFeedbackGenerator *hold = nil, *button = nil;
    if (!hold) {
        hold = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
        button = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    }
    [(kind == Haptic::hold ? hold : button) impactOccurred];
}

void keys_button_place(Rect r)
{
    if (!toolbar || !toolbar.keys) return;
    UIView *view = toolbar.keys.superview;
    CGRect f = CGRectMake(r.x, r.y, r.w, r.h);
    if (view) f = [view convertRect:f fromView:nil];
    toolbar.keys.frame = f;
    // Narrower than the capsule (a side band): the keyboard symbol alone, a glass circle.
    for (UIView *sub in toolbar.keys.contentView.subviews) {
        if (![sub isKindOfClass:UIButton.class]) continue;
        UIButton *b = (UIButton *)sub;
        UIButtonConfiguration *c = b.configuration;
        c.title = r.w < kCornerWidth ? nil : @"Keys";
        b.configuration = c;
    }
}

void keys_button_set(bool on)
{
    if (!toolbar || !toolbar.keys) return;
    for (UIView *sub in toolbar.keys.contentView.subviews) {
        if (![sub isKindOfClass:UIButton.class]) continue;
        UIButton *b = (UIButton *)sub;
        UIButtonConfiguration *c = b.configuration;
        // Lit while the keyboard is up (lane C13: the button is its toggle): the accent tint
        // over a faint accent fill, as a toolbar item that is on.
        c.baseForegroundColor = on ? accent_colour() : text_colour();
        c.background.backgroundColor = on ? [accent_colour() colorWithAlphaComponent:0.22] : UIColor.clearColor;
        c.background.cornerRadius = kBar / 2;
        b.configuration = c;
        b.accessibilityValue = on ? @"on" : @"off";
    }
}

void toolbar_show(bool show)
{
    if (toolbar) fade_show(toolbar.holder, show);
}

bool app_active()
{
    return UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
}

// Background execution (lane C22): one task at a time; the expiration handler runs on the main
// thread (the game's), marks the time up and ends the task, as the system requires.
UIBackgroundTaskIdentifier background_task = UIBackgroundTaskInvalid;
std::atomic<bool> background_expired{false};
bool background_task_begin(const char *name)
{
    if (background_task != UIBackgroundTaskInvalid) return true;
    background_expired = false;
    UIApplication *app = UIApplication.sharedApplication;
    background_task = [app beginBackgroundTaskWithName:[NSString stringWithUTF8String:name ? name : "game"]
                                     expirationHandler:^{
                                         background_expired = true;
                                         if (background_task != UIBackgroundTaskInvalid) {
                                             [UIApplication.sharedApplication endBackgroundTask:background_task];
                                             background_task = UIBackgroundTaskInvalid;
                                         }
                                     }];
    return background_task != UIBackgroundTaskInvalid;
}
void background_task_end()
{
    if (background_task == UIBackgroundTaskInvalid) return;
    [UIApplication.sharedApplication endBackgroundTask:background_task];
    background_task = UIBackgroundTaskInvalid;
}
bool background_task_expired() { return background_expired; }
double background_time_remaining()
{
    NSTimeInterval t = UIApplication.sharedApplication.backgroundTimeRemaining;
    return t >= 1e6 ? -1 : (double)t;     // DBL_MAX while in the foreground
}

namespace {
bool present_picker(void *native_window, NSArray<UTType *> *types, void (*done)(void *, const char *), void *user)
{
    UIWindow *window = (__bridge UIWindow *)native_window;
    UIViewController *parent = window.rootViewController;
    if (!parent || active_picker) return false;
    while (parent.presentedViewController) parent = parent.presentedViewController;
    RA2ImportPicker *picker = [RA2ImportPicker new];
    picker.done = done;
    picker.user = user;
    picker.controller = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types asCopy:NO];
    picker.controller.delegate = picker;
    picker.controller.allowsMultipleSelection = NO;
    // SDL's view stays attached under the picker (Outpost 2's iOS host found the
    // root view resized after a sheet otherwise).
    picker.controller.modalPresentationStyle = UIModalPresentationOverFullScreen;
    active_picker = picker;
    [parent presentViewController:picker.controller animated:YES completion:nil];
    return true;
}
}  // namespace

bool pick_import_folder(void *native_window, void (*done)(void *, const char *), void *user)
{
    return present_picker(native_window, @[UTTypeFolder], done, user);
}
// Folders, .zip and .rar (libarchive: mod_import.cpp); RAR by RARLAB's type (declared in Info.plist) and by its
// extension, for a file the Files app typed otherwise.
bool pick_mod_source(void *native_window, void (*done)(void *, const char *), void *user)
{
    NSMutableArray<UTType *> *types = [NSMutableArray arrayWithObjects:UTTypeFolder, UTTypeZIP, nil];
    if (UTType *rar = [UTType typeWithIdentifier:@"com.rarlab.rar-archive"]) [types addObject:rar];
    if (UTType *rar = [UTType typeWithFilenameExtension:@"rar"]) [types addObject:rar];
    return present_picker(native_window, types, done, user);
}

#endif

}  // namespace hostos
