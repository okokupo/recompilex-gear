#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "DisplayMode.hpp"
#include "GameMeta.hpp"
#include "InputProfile.hpp"
#include "LiveContainerTweaks.hpp"
#include "PaddleRows.hpp"
#include "ReturnToLibrary.hpp"
#include "ViewportLayout.hpp"
#import "GearMenu.h"
#import "LauncherSettingsVC.h"
#include "TaskMemoryMetrics.hpp"
#include "ThreadUse.hpp"

#include <cerrno>
#include <crt_externs.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <os/proc.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <vector>

namespace {

using GuestEntry = void (*)(void*);
using StartGuest = void (*)(void (*)(void*, void*), void*);
using EnterGuestMainStack = void (*)(void*, GuestEntry);
using SyncWrittenPaths = void (*)();

int processArgumentCount = 0;
char** processArguments = nullptr;
std::vector<std::uint64_t> guestArguments;
GuestEntry guestEntry = nullptr;
EnterGuestMainStack enterGuestMainStack = nullptr;
std::atomic<std::uint64_t> presentedFrames{0};
bool quitting = false;
rx::player::ParkWatch parkWatch;

enum LibrarySettingRow : NSInteger { DiagnosticsRow, DrawThreadsRow, GraphicsPassesRow, DisplayRateRow, ShaderMathRow, ImportGameRow, LibrarySettingCount };

NSString* const DiagnosticsKey = @"RXShowDiagnostics";
NSString* const DrawThreadsKey = @"RXDrawOnMoreCores";
NSString* const GraphicsPassesKey = @"RXFasterGraphicsPasses";
NSString* const DisplayRateKey = @"RXHoldDisplayRate";
NSString* const ShaderMathKey = @"RXFasterShaderMath";
NSString* const HiddenGamesKey = @"RXHiddenGames";
NSString* const FileGamePrefix = @"RecompileX-Game-";
NSString* const FileGameSuffix = @".dylib.disabled";
NSString* const DisplayModeKey = @"RXDisplayMode";
NSString* const DisplayZoomKey = @"RXDisplayZoom";
NSString* const DisplayOffsetXKey = @"RXDisplayOffsetX";
NSString* const DisplayOffsetYKey = @"RXDisplayOffsetY";

NSString* LiveContainerTweaks() {
    static NSString* const tweaks = [] () -> NSString* {
        const auto folder = rx::player::LiveContainerTweaksFolder();
        if (!folder) return nil;
        const std::string text = folder->string();
        return [NSFileManager.defaultManager stringWithFileSystemRepresentation:text.c_str() length:text.size()];
    }();
    return tweaks;
}

NSString* LibraryStamp(NSString* path) {
    NSDictionary* attributes = [NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if (attributes == nil) return nil;
    return [NSString stringWithFormat:@"%@:%llu:%.0f", path.lastPathComponent, attributes.fileSize,
        attributes.fileModificationDate.timeIntervalSince1970];
}

UIColor* AccentColor() {
    return [UIColor colorWithRed:0.89 green:0.23 blue:0.26 alpha:1.0];
}

UIColor* SilverColor() {
    return [UIColor colorWithRed:0.78 green:0.80 blue:0.84 alpha:1.0];
}

UIColor* PanelColor() {
    return [UIColor colorWithRed:0.06 green:0.07 blue:0.08 alpha:1.0];
}

bool IsDirectory(NSString* path) {
    BOOL directory = NO;
    return [[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&directory] && directory;
}

NSString* DocumentsPath() {
    return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
}

NSString* InputProfilePath(NSString* titleId) {
    NSString* name = titleId.length ? [NSString stringWithFormat:@"anyps5-input.%@.ini", titleId] : @"anyps5-input.ini";
    return [DocumentsPath() stringByAppendingPathComponent:name];
}

std::string DataBytes(NSData* data) {
    if (data == nil || data.length == 0) return {};
    return std::string(static_cast<const char*>(data.bytes), static_cast<std::size_t>(data.length));
}

std::string ReadFileBytes(NSString* path) {
    return DataBytes([NSData dataWithContentsOfFile:path]);
}

NSString* InputText(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
}

NSString* WriteFileAtomically(NSString* path, std::string_view text) {
    NSString* temporary = [path stringByAppendingString:@".tmp"];
    const char* temporaryName = temporary.fileSystemRepresentation;
    const int descriptor = open(temporaryName, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (descriptor < 0) return [NSString stringWithFormat:@"无法创建 %@：%s", temporary.lastPathComponent, std::strerror(errno)];
    std::size_t written = 0;
    int reason = 0;
    while (written < text.size()) {
        const ssize_t count = write(descriptor, text.data() + written, text.size() - written);
        if (count > 0) written += static_cast<std::size_t>(count);
        else if (count < 0 && errno == EINTR) continue;
        else {
            reason = count < 0 ? errno : EIO;
            break;
        }
    }
    if (reason == 0 && fsync(descriptor) != 0) reason = errno;
    if (close(descriptor) != 0 && reason == 0) reason = errno;
    if (reason == 0 && rename(temporaryName, path.fileSystemRepresentation) != 0) reason = errno;
    if (reason != 0) unlink(temporaryName);
    return reason == 0 ? nil : [NSString stringWithFormat:@"无法写入 %@：%s", path.lastPathComponent, std::strerror(reason)];
}

void AnchorPopover(UIAlertController* alert, UIView* view) {
    alert.popoverPresentationController.sourceView = view;
    alert.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(view.bounds), CGRectGetMidY(view.bounds), 1, 1);
}

void ShowUnsavedAlert(UIViewController* presenter, NSString* message) {
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"未保存" message:message preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
    AnchorPopover(alert, presenter.view);
    [presenter presentViewController:alert animated:YES completion:nil];
}

NSString* ButtonLabel(std::size_t index) {
    return InputText(rx::player::ControllerButtonLabels[index]);
}

NSString* TargetText(const rx::player::InputProfile& profile, const rx::player::InputProfile& shared, std::size_t index) {
    const auto effective = profile.Effective(rx::player::ControllerButtons[index], shared);
    const auto row = rx::player::TargetIndex(effective.target);
    const auto label = row < rx::player::PadButtonLabels.size() ? rx::player::PadButtonLabels[row]
                                                               : effective.target == rx::player::NoneTarget ? std::string_view{"无"} : effective.target;
    switch (effective.source) {
        case rx::player::TargetSource::Invalid: return @"无效";
        case rx::player::TargetSource::SharedFile: return [NSString stringWithFormat:@"%@（共享文件）", InputText(label)];
        case rx::player::TargetSource::Default: return [NSString stringWithFormat:@"%@（默认）", InputText(label)];
        default: return InputText(label);
    }
}

void RedirectOutput(NSString* path) {
    NSFileManager* files = [NSFileManager defaultManager];
    if ([files fileExistsAtPath:path]) {
        NSString* previous = [[path stringByDeletingPathExtension] stringByAppendingString:@"-previous"];
        NSArray<NSString*>* kept = @[path, [previous stringByAppendingString:@".log"], [previous stringByAppendingString:@"-2.log"], [previous stringByAppendingString:@"-3.log"]];
        [files removeItemAtPath:kept.lastObject error:nil];
        for (NSUInteger index = kept.count - 1; index > 0; --index) [files moveItemAtPath:kept[index - 1] toPath:kept[index] error:nil];
    }
    if (std::freopen(path.fileSystemRepresentation, "w", stderr) == nullptr) return;
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    if (dup2(fileno(stderr), fileno(stdout)) >= 0) std::setvbuf(stdout, nullptr, _IOLBF, 0);
}

void BuildGuestArguments() {
    guestArguments.push_back(static_cast<std::uint64_t>(processArgumentCount));
    for (int index = 0; index < processArgumentCount; ++index) guestArguments.push_back(reinterpret_cast<std::uint64_t>(processArguments[index]));
    guestArguments.push_back(0);
    for (char** variable = *_NSGetEnviron(); variable != nullptr && *variable != nullptr; ++variable) guestArguments.push_back(reinterpret_cast<std::uint64_t>(*variable));
    guestArguments.push_back(0);
}

void RunGuest(void* block, void*) {
    try {
        enterGuestMainStack(block, guestEntry);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "player: the game stopped: %s\n", error.what());
    }
    std::abort();
}

void CountPresentedFrames() {
    Class layer = NSClassFromString(@"CAMetalLayer");
    SEL selector = NSSelectorFromString(@"nextDrawable");
    Method method = layer ? class_getInstanceMethod(layer, selector) : nullptr;
    if (method == nullptr) return;
    IMP original = method_getImplementation(method);
    method_setImplementation(method, imp_implementationWithBlock(^id(id target) {
        presentedFrames.fetch_add(1, std::memory_order_relaxed);
        return reinterpret_cast<id (*)(id, SEL)>(original)(target, selector);
    }));
}

bool ValidTitleId(NSString* value) {
    if (value.length == 0 || value.length > 16) return false;
    NSCharacterSet* allowed = [NSCharacterSet characterSetWithCharactersInString:@"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"];
    return [value rangeOfCharacterFromSet:allowed.invertedSet].location == NSNotFound;
}

NSDictionary* ReadJson(NSString* path) {
    NSData* data = [NSData dataWithContentsOfFile:path];
    if (data == nil) return nil;
    id object = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    return [object isKindOfClass:[NSDictionary class]] ? object : nil;
}

NSString* StringValue(id value) {
    return [value isKindOfClass:[NSString class]] && [value length] > 0 ? value : nil;
}

NSString* EmbeddedTitle(NSString* library) {
    const auto text = rx::player::LibraryMetaText(std::filesystem::path(library.fileSystemRepresentation));
    if (!text) return nil;
    NSData* data = [NSData dataWithBytes:text->data() length:static_cast<NSUInteger>(text->size())];
    id object = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    return StringValue([object isKindOfClass:[NSDictionary class]] ? object[@"title"] : nil);
}

NSDictionary* GameParameters(NSString* folder) {
    return ReadJson([folder stringByAppendingPathComponent:@"sce_sys/param.json"]);
}

NSString* ParameterTitleId(NSDictionary* parameters) {
    NSString* titleId = StringValue(parameters[@"titleId"]);
    return ValidTitleId(titleId) ? titleId : nil;
}

NSString* ParameterTitle(NSDictionary* parameters) {
    NSDictionary* localized = [parameters[@"localizedParameters"] isKindOfClass:[NSDictionary class]] ? parameters[@"localizedParameters"] : nil;
    NSString* language = StringValue(localized[@"defaultLanguage"]);
    NSDictionary* entry = language && [localized[language] isKindOfClass:[NSDictionary class]] ? localized[language] : nil;
    return StringValue(entry[@"titleName"]);
}

void Report(NSString* message) {
    std::fprintf(stderr, "player: %s\n", message.UTF8String);
}

void SyncWrittenPathsNow() {
    const auto sync = reinterpret_cast<SyncWrittenPaths>(dlsym(RTLD_DEFAULT, "SyncWrittenPaths_nid_no_patch"));
    if (sync == nullptr) return;
    try {
        sync();
        Report(@"quit: the written paths are synced");
    } catch (const std::exception& error) {
        Report([NSString stringWithFormat:@"quit: the written paths sync failed: %s", error.what()]);
    } catch (...) {
        Report(@"quit: the written paths sync failed with an unknown error");
    }
}

void SyncWrittenPathsInBackground() {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{ SyncWrittenPathsNow(); });
}

UIWindowScene* ActiveWindowScene() {
    UIWindowScene* fallback = nil;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) continue;
        if (scene.activationState == UISceneActivationStateForegroundActive) return (UIWindowScene*)scene;
        if (fallback == nil || scene.activationState == UISceneActivationStateForegroundInactive) fallback = (UIWindowScene*)scene;
    }
    return fallback;
}

NSString* SceneState(UISceneActivationState state) {
    switch (state) {
    case UISceneActivationStateForegroundActive: return @"active";
    case UISceneActivationStateForegroundInactive: return @"inactive";
    case UISceneActivationStateBackground: return @"background";
    default: return @"unattached";
    }
}

void ReportAppState(NSString* event) {
    const double available = static_cast<double>(os_proc_available_memory()) / (1024.0 * 1024.0);
    NSProcessInfo* process = NSProcessInfo.processInfo;
    std::fprintf(stderr, "player: app state %s, %.0f MB free, heat %ld, low power %d\n", event.UTF8String, available, static_cast<long>(process.thermalState), process.lowPowerModeEnabled ? 1 : 0);
}

std::vector<rx::player::ThreadTimes> CurrentThreadTimes() {
    std::vector<rx::player::ThreadTimes> times;
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) return times;
    times.reserve(count);
    constexpr std::uint64_t Second = 1000000000;
    constexpr std::uint64_t Microsecond = 1000;
    for (mach_msg_type_number_t index = 0; index < count; ++index) {
        thread_identifier_info_data_t identity{};
        thread_basic_info_data_t basic{};
        thread_extended_info_data_t extended{};
        mach_msg_type_number_t identityCount = THREAD_IDENTIFIER_INFO_COUNT;
        mach_msg_type_number_t basicCount = THREAD_BASIC_INFO_COUNT;
        mach_msg_type_number_t extendedCount = THREAD_EXTENDED_INFO_COUNT;
        if (thread_info(threads[index], THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&identity), &identityCount) == KERN_SUCCESS &&
            thread_info(threads[index], THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&basic), &basicCount) == KERN_SUCCESS) {
            rx::player::ThreadTimes entry;
            entry.id = identity.thread_id;
            entry.user = static_cast<std::uint64_t>(basic.user_time.seconds) * Second + static_cast<std::uint64_t>(basic.user_time.microseconds) * Microsecond;
            entry.system = static_cast<std::uint64_t>(basic.system_time.seconds) * Second + static_cast<std::uint64_t>(basic.system_time.microseconds) * Microsecond;
            if (thread_info(threads[index], THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&extended), &extendedCount) == KERN_SUCCESS)
                entry.name.assign(extended.pth_name, strnlen(extended.pth_name, sizeof(extended.pth_name)));
            times.push_back(std::move(entry));
        }
        mach_port_deallocate(mach_task_self(), threads[index]);
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_act_t));
    return times;
}

dispatch_source_t StartThreadReports() {
    constexpr std::uint64_t Interval = 10 * NSEC_PER_SEC;
    constexpr std::size_t Shown = 28;
    dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    if (timer == nil) return nil;
    __block rx::player::ThreadUse use;
    __block std::uint64_t before = 0;
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, Interval), Interval, NSEC_PER_SEC);
    dispatch_source_set_event_handler(timer, ^{
        const std::uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        const std::string report = use.Report(CurrentThreadTimes(), before == 0 ? 0 : now - before, Shown);
        before = now;
        NSProcessInfo* process = NSProcessInfo.processInfo;
        if (!report.empty()) std::fprintf(stderr, "player: %s; heat %ld, low power %d\n", report.c_str(), static_cast<long>(process.thermalState), process.lowPowerModeEnabled ? 1 : 0);
    });
    dispatch_resume(timer);
    return timer;
}

void ReportGeometry(NSString* moment, NSArray<UIWindow*>* windows) {
    UIScreen* screen = UIScreen.mainScreen;
    NSMutableString* text = [NSMutableString stringWithFormat:@"geometry %@: main screen %@ native %@ scale %.1f", moment,
        NSStringFromCGRect(screen.bounds), NSStringFromCGRect(screen.nativeBounds), screen.scale];
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) continue;
        UIWindowScene* windowScene = (UIWindowScene*)scene;
        [text appendFormat:@"; scene %p %@ bounds %@ orientation %ld screen %@ windows %lu", windowScene, SceneState(scene.activationState),
            NSStringFromCGRect(windowScene.coordinateSpace.bounds), static_cast<long>(windowScene.effectiveGeometry.interfaceOrientation),
            NSStringFromCGRect(windowScene.screen.bounds), static_cast<unsigned long>(windowScene.windows.count)];
    }
    for (UIWindow* window in windows)
        [text appendFormat:@"; window %@ %p frame %@ scene %p hidden %d key %d", NSStringFromClass([window class]), window,
            NSStringFromCGRect(window.frame), window.windowScene, window.hidden, window.isKeyWindow];
    Report(text);
}

NSString* DisplayKey(NSString* base, NSString* titleId) {
    return [NSString stringWithFormat:@"%@.%@", base, titleId.length ? titleId : @"Game"];
}

NSString* DisplayTitle(rx::player::DisplayMode mode, double zoom) {
    switch (mode) {
    case rx::player::DisplayMode::Fill: return @"填充";
    case rx::player::DisplayMode::Stretch: return @"拉伸";
    case rx::player::DisplayMode::Zoom: return [NSString stringWithFormat:@"缩放 %.0f%%", rx::player::ClampZoom(zoom) * 100.0];
    default: return @"适应";
    }
}

rx::player::ViewportLayout ViewportLayoutFor(rx::player::DisplayMode mode, double zoom, rx::player::ViewportOffset offset, CGSize size) {
    const auto scale = rx::player::ComputeDisplayScale(mode, zoom, size.width, size.height);
    const rx::player::ViewportSize screen{size.width, size.height};
    return rx::player::ComputeViewport(screen, {}, rx::player::ScaledSize(rx::player::ContainedSize(size.width, size.height), scale), offset);
}

UIView* MetalView(UIView* view) {
    if (view == nil) return nil;
    if ([view.layer isKindOfClass:[CAMetalLayer class]]) return view;
    for (UIView* child in view.subviews) {
        UIView* found = MetalView(child);
        if (found != nil) return found;
    }
    return nil;
}

BOOL AttachWindow(UIWindow* window) {
    UIWindowScene* scene = ActiveWindowScene();
    if (window == nil || scene == nil) return NO;
    BOOL changed = NO;
    if (window.windowScene != scene) {
        window.windowScene = scene;
        changed = YES;
    }
    const CGRect bounds = scene.coordinateSpace.bounds;
    if (!CGRectEqualToRect(window.frame, bounds)) {
        window.frame = bounds;
        changed = YES;
    }
    return changed;
}

}

@interface RxGame : NSObject
@property(nonatomic, copy) NSString* titleId;
@property(nonatomic, copy) NSString* title;
@property(nonatomic, copy) NSString* library;
@property(nonatomic, copy) NSString* data;
@property(nonatomic, copy) NSString* metadata;
@property(nonatomic, assign) BOOL legacy;
@property(nonatomic, assign) BOOL file;
- (NSString*)displayTitle;
- (UIImage*)icon;
@end

@implementation RxGame

- (NSString*)displayTitle {
    if (self.title.length) return self.title;
    if (self.titleId.length) return self.titleId;
    return @"游戏";
}

- (UIImage*)icon {
    if (self.data == nil) return nil;
    return [UIImage imageWithContentsOfFile:[self.data stringByAppendingPathComponent:@"sce_sys/icon0.png"]];
}

@end

@interface RxLibrary : NSObject
+ (NSArray<RxGame*>*)scan;
+ (NSString*)prepareRootForGame:(RxGame*)game error:(NSString**)error;
+ (BOOL)removeGame:(RxGame*)game withFiles:(BOOL)withFiles hidden:(BOOL*)hidden error:(NSString**)error;
@end

@implementation RxLibrary

+ (NSMutableDictionary<NSString*, NSString*>*)dataFolders {
    NSString* documents = DocumentsPath();
    NSFileManager* files = [NSFileManager defaultManager];
    NSMutableDictionary<NSString*, NSString*>* found = [NSMutableDictionary dictionary];
    void (^consider)(NSString*) = ^(NSString* folder) {
        NSString* titleId = ParameterTitleId(GameParameters(folder));
        if (titleId == nil) return;
        BOOL legacy = [folder isEqualToString:[documents stringByAppendingPathComponent:@"app0"]];
        if (found[titleId] == nil || legacy) found[titleId] = folder;
    };
    NSString* roots = [documents stringByAppendingPathComponent:@"RecompileX"];
    for (NSString* titleId in [files contentsOfDirectoryAtPath:roots error:nil] ?: @[]) {
        NSString* app0 = [[roots stringByAppendingPathComponent:titleId] stringByAppendingPathComponent:@"app0"];
        NSDictionary* attributes = [files attributesOfItemAtPath:app0 error:nil];
        if ([attributes.fileType isEqualToString:NSFileTypeDirectory]) consider(app0);
    }
    for (NSString* name in [files contentsOfDirectoryAtPath:documents error:nil] ?: @[]) {
        if ([name hasPrefix:@"."] || [name isEqualToString:@"RecompileX"]) continue;
        NSString* folder = [documents stringByAppendingPathComponent:name];
        if (!IsDirectory(folder)) continue;
        consider(folder);
        if ([name isEqualToString:@"app0"]) continue;
        for (NSString* inner in [files contentsOfDirectoryAtPath:folder error:nil] ?: @[]) {
            NSString* nested = [folder stringByAppendingPathComponent:inner];
            if (![inner hasPrefix:@"."] && IsDirectory(nested)) consider(nested);
        }
    }
    return found;
}

+ (NSArray<RxGame*>*)scan {
    NSString* documents = DocumentsPath();
    NSString* frameworks = NSBundle.mainBundle.privateFrameworksPath;
    NSString* bundle = NSBundle.mainBundle.bundlePath;
    NSFileManager* files = [NSFileManager defaultManager];
    NSMutableDictionary<NSString*, NSString*>* data = [self dataFolders];
    NSMutableArray<RxGame*>* games = [NSMutableArray array];
    NSMutableSet<NSString*>* titled = [NSMutableSet set];
    NSArray* hiddenList = [NSUserDefaults.standardUserDefaults arrayForKey:HiddenGamesKey] ?: @[];
    NSSet* hidden = [NSSet setWithArray:hiddenList];
    NSString* tweaks = LiveContainerTweaks();
    for (NSString* name in (tweaks ? [files contentsOfDirectoryAtPath:tweaks error:nil] : nil) ?: @[]) {
        if (![name hasPrefix:FileGamePrefix] || ![name hasSuffix:FileGameSuffix]) continue;
        NSString* titleId = [name substringWithRange:NSMakeRange(FileGamePrefix.length, name.length - FileGamePrefix.length - FileGameSuffix.length)];
        if (!ValidTitleId(titleId) || [titled containsObject:titleId]) continue;
        RxGame* game = [[RxGame alloc] init];
        game.titleId = titleId;
        game.library = [tweaks stringByAppendingPathComponent:name];
        game.metadata = [tweaks stringByAppendingPathComponent:[NSString stringWithFormat:@"%@%@.json", FileGamePrefix, titleId]];
        game.file = YES;
        game.data = data[titleId];
        NSDictionary* metadata = ReadJson(game.metadata);
        game.title = (game.data ? ParameterTitle(GameParameters(game.data)) : nil) ?: EmbeddedTitle(game.library) ?: StringValue(metadata[@"title"]);
        [games addObject:game];
        [titled addObject:titleId];
    }
    for (NSString* name in [files contentsOfDirectoryAtPath:frameworks error:nil] ?: @[]) {
        if (![name hasPrefix:@"Game-"] || ![name hasSuffix:@".dylib"]) continue;
        NSString* titleId = [name substringWithRange:NSMakeRange(5, name.length - 11)];
        if (!ValidTitleId(titleId) || [titled containsObject:titleId]) continue;
        if ([hidden containsObject:LibraryStamp([frameworks stringByAppendingPathComponent:name]) ?: @""]) continue;
        RxGame* game = [[RxGame alloc] init];
        game.titleId = titleId;
        game.library = [frameworks stringByAppendingPathComponent:name];
        game.metadata = [bundle stringByAppendingPathComponent:[NSString stringWithFormat:@"RxGame-%@.json", titleId]];
        game.data = data[titleId];
        NSDictionary* metadata = ReadJson(game.metadata);
        game.title = (game.data ? ParameterTitle(GameParameters(game.data)) : nil) ?: EmbeddedTitle(game.library) ?: StringValue(metadata[@"title"]);
        [games addObject:game];
        [titled addObject:titleId];
    }
    NSString* legacyLibrary = [frameworks stringByAppendingPathComponent:@"Game.dylib"];
    if ([files fileExistsAtPath:legacyLibrary] && ![hidden containsObject:LibraryStamp(legacyLibrary) ?: @""]) {
        NSString* app0 = [documents stringByAppendingPathComponent:@"app0"];
        NSDictionary* parameters = IsDirectory(app0) ? GameParameters(app0) : nil;
        NSString* titleId = ParameterTitleId(parameters);
        if (titleId == nil || ![titled containsObject:titleId]) {
            RxGame* game = [[RxGame alloc] init];
            game.titleId = titleId;
            game.title = ParameterTitle(parameters);
            game.library = legacyLibrary;
            game.data = IsDirectory(app0) ? app0 : nil;
            game.legacy = YES;
            [games addObject:game];
        }
    }
    [games sortUsingComparator:^NSComparisonResult(RxGame* left, RxGame* right) {
        return [[left displayTitle] localizedCaseInsensitiveCompare:[right displayTitle]];
    }];
    return games;
}

+ (BOOL)removeGame:(RxGame*)game withFiles:(BOOL)withFiles hidden:(BOOL*)hidden error:(NSString**)error {
    NSFileManager* files = [NSFileManager defaultManager];
    NSString* documents = DocumentsPath();
    *hidden = NO;
    NSString* stamp = LibraryStamp(game.library);
    NSError* failure = nil;
    if ([files removeItemAtPath:game.library error:&failure]) {
        if (game.metadata) [files removeItemAtPath:game.metadata error:nil];
    } else if (game.file || stamp == nil) {
        *error = [NSString stringWithFormat:@"无法移除游戏：%@", failure.localizedDescription];
        return NO;
    } else {
        NSMutableArray* list = [([NSUserDefaults.standardUserDefaults arrayForKey:HiddenGamesKey] ?: @[]) mutableCopy];
        if (![list containsObject:stamp]) [list addObject:stamp];
        [NSUserDefaults.standardUserDefaults setObject:list forKey:HiddenGamesKey];
        *hidden = YES;
    }
    if (!withFiles) return YES;
    NSMutableArray<NSString*>* folders = [NSMutableArray array];
    if (game.data && [game.data hasPrefix:[documents stringByAppendingString:@"/"]]) [folders addObject:game.data];
    if (game.titleId) [folders addObject:[[documents stringByAppendingPathComponent:@"RecompileX"] stringByAppendingPathComponent:game.titleId]];
    for (NSString* folder in folders) {
        if ([files fileExistsAtPath:folder] && ![files removeItemAtPath:folder error:&failure]) {
            *error = [NSString stringWithFormat:@"游戏已移除，但 %@ 无法删除：%@", folder.lastPathComponent, failure.localizedDescription];
            return NO;
        }
    }
    return YES;
}

+ (NSString*)prepareRootForGame:(RxGame*)game error:(NSString**)error {
    NSString* documents = DocumentsPath();
    NSString* legacyData = [documents stringByAppendingPathComponent:@"app0"];
    if (game.legacy || [game.data isEqualToString:legacyData]) return documents;
    NSFileManager* files = [NSFileManager defaultManager];
    NSString* root = [[documents stringByAppendingPathComponent:@"RecompileX"] stringByAppendingPathComponent:game.titleId];
    NSString* app0 = [root stringByAppendingPathComponent:@"app0"];
    if ([game.data isEqualToString:app0]) return root;
    NSError* failure = nil;
    if (![files createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:&failure]) {
        *error = [NSString stringWithFormat:@"无法创建游戏文件夹：%@", failure.localizedDescription];
        return nil;
    }
    if (![game.data hasPrefix:[documents stringByAppendingString:@"/"]]) {
        *error = @"游戏数据必须位于本 app 的 Documents 文件夹内。";
        return nil;
    }
    NSString* relative = [@"../.." stringByAppendingPathComponent:[game.data substringFromIndex:documents.length + 1]];
    NSDictionary* attributes = [files attributesOfItemAtPath:app0 error:nil];
    if (attributes != nil) {
        if ([attributes.fileType isEqualToString:NSFileTypeSymbolicLink] &&
            [[files destinationOfSymbolicLinkAtPath:app0 error:nil] isEqualToString:relative]) return root;
        if (![files removeItemAtPath:app0 error:&failure]) {
            *error = [NSString stringWithFormat:@"无法更新游戏文件夹链接：%@", failure.localizedDescription];
            return nil;
        }
    }
    if (![files createSymbolicLinkAtPath:app0 withDestinationPath:relative error:&failure]) {
        *error = [NSString stringWithFormat:@"无法链接游戏数据：%@", failure.localizedDescription];
        return nil;
    }
    return root;
}

@end

@interface RxPassthroughWindow : UIWindow
@end

@implementation RxPassthroughWindow

- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    return nil;
}

@end

@interface RxDiagnostics : NSObject
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) UILabel* label;
@property(nonatomic, strong) NSTimer* timer;
@property(nonatomic, assign) std::uint64_t lastFrames;
@property(nonatomic, assign) CFTimeInterval lastTime;
- (double)cpuPercent;
@end

@implementation RxDiagnostics

+ (BOOL)enabled {
    return [[NSUserDefaults standardUserDefaults] boolForKey:DiagnosticsKey];
}

+ (void)setEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:DiagnosticsKey];
}

- (void)showInScene:(UIWindowScene*)scene {
    if (self.window == nil) {
        self.window = scene ? [[RxPassthroughWindow alloc] initWithWindowScene:scene] : [[RxPassthroughWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        self.window.windowLevel = UIWindowLevelNormal + 50;
        self.window.backgroundColor = UIColor.clearColor;
        self.window.userInteractionEnabled = NO;
        UIViewController* controller = [[UIViewController alloc] init];
        controller.view.backgroundColor = UIColor.clearColor;
        controller.view.userInteractionEnabled = NO;
        self.window.rootViewController = controller;
        self.label = [[UILabel alloc] init];
        self.label.translatesAutoresizingMaskIntoConstraints = NO;
        self.label.numberOfLines = 0;
        self.label.font = [UIFont monospacedDigitSystemFontOfSize:11 weight:UIFontWeightSemibold];
        self.label.textColor = UIColor.whiteColor;
        self.label.backgroundColor = [UIColor colorWithWhite:0 alpha:0.6];
        self.label.layer.cornerRadius = 6;
        self.label.layer.masksToBounds = YES;
        [controller.view addSubview:self.label];
        UILayoutGuide* safe = controller.view.safeAreaLayoutGuide;
        [NSLayoutConstraint activateConstraints:@[
            [self.label.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:8],
            [self.label.topAnchor constraintEqualToAnchor:safe.topAnchor constant:8],
        ]];
    }
    self.window.hidden = NO;
    self.lastFrames = presentedFrames.load(std::memory_order_relaxed);
    self.lastTime = CACurrentMediaTime();
    [self update];
    if (self.timer == nil) {
        self.timer = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(update) userInfo:nil repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
    }
    UIDevice.currentDevice.batteryMonitoringEnabled = YES;
}

- (void)hide {
    [self.timer invalidate];
    self.timer = nil;
    self.window.hidden = YES;
}

- (double)cpuPercent {
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) return -1;
    double total = 0;
    for (mach_msg_type_number_t index = 0; index < count; ++index) {
        thread_basic_info_data_t info{};
        mach_msg_type_number_t size = THREAD_BASIC_INFO_COUNT;
        if (thread_info(threads[index], THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &size) == KERN_SUCCESS &&
            (info.flags & TH_FLAGS_IDLE) == 0)
            total += static_cast<double>(info.cpu_usage) / TH_USAGE_SCALE * 100.0;
        mach_port_deallocate(mach_task_self(), threads[index]);
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_t));
    return total;
}

- (NSString*)footprintText {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_REV1_COUNT;
    const kern_return_t result = task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count);
    const auto footprint = rx::player::TaskCurrentFootprintFromInfo(result == KERN_SUCCESS, static_cast<std::uint32_t>(count),
        static_cast<std::uint32_t>(TASK_VM_INFO_REV1_COUNT), static_cast<std::uint64_t>(info.phys_footprint));
    if (!footprint) return @"未知";
    return [NSString stringWithFormat:@"%.0f MB", static_cast<double>(*footprint) / (1024.0 * 1024.0)];
}

- (NSString*)heat {
    switch (NSProcessInfo.processInfo.thermalState) {
    case NSProcessInfoThermalStateNominal: return @"正常";
    case NSProcessInfoThermalStateFair: return @"温热";
    case NSProcessInfoThermalStateSerious: return @"发热";
    case NSProcessInfoThermalStateCritical: return @"过热";
    }
    return @"未知";
}

- (NSString*)battery {
    UIDevice* device = UIDevice.currentDevice;
    if (device.batteryLevel < 0) return @"未知";
    NSString* state = device.batteryState == UIDeviceBatteryStateCharging ? @" 充电中" : device.batteryState == UIDeviceBatteryStateFull ? @" 已充满" : @"";
    return [NSString stringWithFormat:@"%.0f%%%@", device.batteryLevel * 100.0, state];
}

- (void)update {
    const CFTimeInterval now = CACurrentMediaTime();
    const std::uint64_t frames = presentedFrames.load(std::memory_order_relaxed);
    const double elapsed = now - self.lastTime;
    const double fps = elapsed > 0 ? static_cast<double>(frames - self.lastFrames) / elapsed : 0;
    self.lastFrames = frames;
    self.lastTime = now;
    const double available = static_cast<double>(os_proc_available_memory()) / (1024.0 * 1024.0);
    self.label.text = [NSString stringWithFormat:@"  帧率 %.0f   CPU %.0f%%  \n  内存占用 %@，可用 %.0f MB  \n  温度 %@   电量 %@  ",
                       fps, [self cpuPercent], [self footprintText], available, [self heat], [self battery]];
}

@end

@interface RxDrawThreads : NSObject
@end

@implementation RxDrawThreads

+ (BOOL)enabled {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    return [defaults objectForKey:DrawThreadsKey] == nil || [defaults boolForKey:DrawThreadsKey];
}

+ (void)setEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:DrawThreadsKey];
}

+ (void)apply {
    if (![RxDrawThreads enabled]) {
        // Presence enables the draw pipeline, even with a value of "0".
        unsetenv("APS5_DRAW_PIPELINE");
        unsetenv("APS5_PIPELINED_DRAWS");
        unsetenv("APS5_PIPELINE_DISPATCH");
        unsetenv("APS5_PIPELINE_DISPATCH_MISSES");
        return;
    }
    setenv("APS5_DRAW_PIPELINE", "1", 0);
    setenv("APS5_PIPELINED_DRAWS", "32", 0);
    setenv("APS5_PIPELINE_DISPATCH", "1", 0);
    setenv("APS5_PIPELINE_DISPATCH_MISSES", "1", 0);
}

@end

@interface RxGraphicsPasses : NSObject
@end

@implementation RxGraphicsPasses

+ (BOOL)enabled {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    return [defaults objectForKey:GraphicsPassesKey] == nil || [defaults boolForKey:GraphicsPassesKey];
}

+ (void)setEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:GraphicsPassesKey];
}

+ (void)apply {
    if (![RxGraphicsPasses enabled]) setenv("RX_LIST_GPU_BUFFERS", "1", 1);
    else if ([[NSUserDefaults standardUserDefaults] objectForKey:GraphicsPassesKey] != nil) unsetenv("RX_LIST_GPU_BUFFERS");
}

@end

@interface RxShaderMath : NSObject
@end

@implementation RxShaderMath

+ (BOOL)enabled {
    return [[NSUserDefaults standardUserDefaults] boolForKey:ShaderMathKey];
}

+ (void)setEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:ShaderMathKey];
}

+ (void)apply {
    if (![RxShaderMath enabled]) return;
    setenv("APS5_HOST_SHADER_MATH", "1", 0);
    setenv("APS5_SHADER_CACHE_NO_PRUNE", "1", 0);
}

@end

@interface RxDisplayRate : NSObject
@property(nonatomic, strong) CADisplayLink* link;
@property(nonatomic, assign) NSUInteger refreshes;
@property(nonatomic, assign) CFTimeInterval countedFrom;
@end

@implementation RxDisplayRate

+ (BOOL)enabled {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    return [defaults objectForKey:DisplayRateKey] == nil || [defaults boolForKey:DisplayRateKey];
}

+ (void)setEnabled:(BOOL)enabled {
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:DisplayRateKey];
}

- (void)holdOnScreen:(UIScreen*)screen {
    if (self.link != nil) return;
    if (![RxDisplayRate enabled]) {
        Report(@"iOS chooses the display's refresh rate");
        return;
    }
    constexpr float Least = 80;
    const float most = static_cast<float>(screen.maximumFramesPerSecond);
    self.link = [CADisplayLink displayLinkWithTarget:self selector:@selector(refresh:)];
    self.link.preferredFrameRateRange = CAFrameRateRangeMake(MIN(Least, most), most, most);
    [self.link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    Report([NSString stringWithFormat:@"the display is asked to stay at %.0f Hz", most]);
}

- (void)refresh:(CADisplayLink*)link {
    constexpr CFTimeInterval Between = 30;
    if (self.countedFrom == 0) self.countedFrom = link.timestamp;
    ++self.refreshes;
    const CFTimeInterval elapsed = link.timestamp - self.countedFrom;
    if (elapsed < Between) return;
    Report([NSString stringWithFormat:@"the display refreshed at %.1f Hz", static_cast<double>(self.refreshes - 1) / elapsed]);
    self.refreshes = 1;
    self.countedFrom = link.timestamp;
}

@end

@interface RxBuildNotice : NSObject
@property(nonatomic, assign) NSUInteger preparing;
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) UILabel* label;
@property(nonatomic, strong) NSTimer* timer;
@end

@implementation RxBuildNotice

- (void)watchInScene:(UIWindowScene*)scene {
    if (self.timer != nil) return;
    self.window = scene ? [[RxPassthroughWindow alloc] initWithWindowScene:scene] : [[RxPassthroughWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.windowLevel = UIWindowLevelNormal + 40;
    self.window.backgroundColor = UIColor.clearColor;
    self.window.userInteractionEnabled = NO;
    UIViewController* controller = [[UIViewController alloc] init];
    controller.view.backgroundColor = UIColor.clearColor;
    controller.view.userInteractionEnabled = NO;
    self.window.rootViewController = controller;
    self.label = [[UILabel alloc] init];
    self.label.translatesAutoresizingMaskIntoConstraints = NO;
    self.label.numberOfLines = 0;
    self.label.textAlignment = NSTextAlignmentCenter;
    self.label.font = [UIFont monospacedDigitSystemFontOfSize:14 weight:UIFontWeightSemibold];
    self.label.textColor = UIColor.whiteColor;
    self.label.backgroundColor = [UIColor colorWithWhite:0 alpha:0.7];
    self.label.layer.cornerRadius = 8;
    self.label.layer.masksToBounds = YES;
    [controller.view addSubview:self.label];
    UILayoutGuide* safe = controller.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [self.label.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [self.label.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor constant:-16],
    ]];
    self.window.hidden = YES;
    self.timer = [NSTimer timerWithTimeInterval:1.0 target:self selector:@selector(update) userInfo:nil repeats:YES];
    [[NSRunLoop mainRunLoop] addTimer:self.timer forMode:NSRunLoopCommonModes];
}

- (void)update {
    constexpr std::uint32_t Noticeable = 3;
    constexpr NSUInteger LongStart = 6;
    static std::uint32_t (*prepared)(std::uint32_t*) = nullptr;
    if (prepared == nullptr) prepared = reinterpret_cast<std::uint32_t (*)(std::uint32_t*)>(dlsym(RTLD_DEFAULT, "AgcDriverPipelinesPrepared_nid_no_patch"));
    std::uint32_t total = 0;
    const std::uint32_t done = prepared != nullptr ? prepared(&total) : 0;
    self.preparing = total != 0 ? self.preparing + 1 : 0;
    if (self.preparing > LongStart) {
        self.label.text = [NSString stringWithFormat:@"  正在准备着色器 %u / %u  \n  部分更新后需准备一次，完成后自动进入游戏。  ", static_cast<unsigned>(done), static_cast<unsigned>(total)];
        self.window.hidden = NO;
        return;
    }
    static std::uint32_t (*running)() = nullptr;
    if (running == nullptr) running = reinterpret_cast<std::uint32_t (*)()>(dlsym(RTLD_DEFAULT, "AgcDriverPipelineBuildSeconds_nid_no_patch"));
    const std::uint32_t seconds = running != nullptr ? running() : 0;
    if (seconds < Noticeable) {
        self.window.hidden = YES;
        return;
    }
    self.label.text = [NSString stringWithFormat:@"  正在编译当前场景的着色器：%u 秒  \n  首次编译较大的着色器可能需要几分钟。  ", static_cast<unsigned>(seconds)];
    self.window.hidden = NO;
}

@end

@interface RxLibraryController : UITableViewController <UIDocumentPickerDelegate>
@property(nonatomic, copy) NSArray<RxGame*>* games;
@property(nonatomic, copy) void (^launch)(RxGame* game);
@end

@implementation RxLibraryController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    self.tableView.backgroundColor = UIColor.blackColor;
    self.tableView.rowHeight = 76;
    self.tableView.cellLayoutMarginsFollowReadableWidth = YES;
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"game"];
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"setting"];
    self.tableView.tableHeaderView = [self header];
    UIRefreshControl* refresh = [[UIRefreshControl alloc] init];
    [refresh addTarget:self action:@selector(reload) forControlEvents:UIControlEventValueChanged];
    self.refreshControl = refresh;
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(reload) name:UIApplicationWillEnterForegroundNotification object:nil];
    [self reload];
}

- (UIView*)header {
    UIView* header = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 104)];
    UIImageView* logo = [[UIImageView alloc] initWithImage:[UIImage imageWithContentsOfFile:[NSBundle.mainBundle pathForResource:@"RecompileXIcon-1024" ofType:@"png"]]];
    logo.translatesAutoresizingMaskIntoConstraints = NO;
    logo.layer.cornerRadius = 12;
    logo.layer.masksToBounds = YES;
    UILabel* eyebrow = [[UILabel alloc] init];
    eyebrow.text = @"游戏库";
    eyebrow.font = [UIFont systemFontOfSize:11 weight:UIFontWeightHeavy];
    eyebrow.textColor = AccentColor();
    UILabel* title = [[UILabel alloc] init];
    title.text = @"RecompileX";
    title.font = [UIFont systemFontOfSize:30 weight:UIFontWeightBold];
    title.textColor = UIColor.whiteColor;
    UIStackView* words = [[UIStackView alloc] initWithArrangedSubviews:@[eyebrow, title]];
    words.axis = UILayoutConstraintAxisVertical;
    words.spacing = 2;
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[logo, words]];
    row.axis = UILayoutConstraintAxisHorizontal;
    row.alignment = UIStackViewAlignmentCenter;
    row.spacing = 14;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [header addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [logo.widthAnchor constraintEqualToConstant:56],
        [logo.heightAnchor constraintEqualToConstant:56],
        [row.leadingAnchor constraintEqualToAnchor:header.readableContentGuide.leadingAnchor constant:4],
        [row.centerYAnchor constraintEqualToAnchor:header.centerYAnchor],
    ]];
    return header;
}

- (void)reload {
    self.games = [RxLibrary scan];
    Report([NSString stringWithFormat:@"library has %lu game(s)", static_cast<unsigned long>(self.games.count)]);
    [self.tableView reloadData];
    [self.refreshControl endRefreshing];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return 2;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    if (section != 0) return LibrarySettingCount;
    return self.games.count > 0 ? static_cast<NSInteger>(self.games.count) : 1;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    return section == 0 ? @"游戏" : @"设置";
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    if (section == 0) return @"把每个游戏的文件夹（含 eboot.bin 和 sce_sys）复制到本应用的 Documents 目录。向左滑动游戏可移除，下拉可刷新。";
    return @"游戏中三指轻点屏幕可打开 RecompileX 菜单，调整显示、查看诊断信息或退出到游戏库。若游戏卡住或画面异常，先关闭“加速图形渲染”，若仍有问题再关闭“多核绘制”。除诊断浮层外，其他开关在下次启动游戏时生效。全局和单个游戏的 env.txt 设置优先。\n\n“加速着色器运算”使用本机的浮点运算规则。首次开启需要重新编译着色器，可能耗时数分钟并占用额外存储空间。原有缓存会保留，关闭后可再次使用。";
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    if (indexPath.section == 1) {
        UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"setting" forIndexPath:indexPath];
        cell.accessoryView = nil;
        cell.accessoryType = UITableViewCellAccessoryNone;
        if (indexPath.row == ImportGameRow) {
            cell.selectionStyle = UITableViewCellSelectionStyleDefault;
            UIListContentConfiguration* addGame = [UIListContentConfiguration cellConfiguration];
            addGame.text = @"添加游戏库文件…";
            addGame.textProperties.color = AccentColor();
            cell.contentConfiguration = addGame;
            cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
            cell.backgroundColor = PanelColor();
            return cell;
        }
        UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
        NSArray<NSString*>* names = @[@"在游戏中显示诊断浮层", @"多核绘制", @"加速图形渲染", @"保持屏幕最高刷新率", @"加速着色器运算"];
        const BOOL states[] = {[RxDiagnostics enabled], [RxDrawThreads enabled], [RxGraphicsPasses enabled], [RxDisplayRate enabled], [RxShaderMath enabled]};
        const SEL actions[] = {@selector(toggleDiagnostics:), @selector(toggleDrawThreads:), @selector(toggleGraphicsPasses:), @selector(toggleDisplayRate:), @selector(toggleShaderMath:)};
        static_assert(sizeof(states) / sizeof(states[0]) == ImportGameRow);
        static_assert(sizeof(actions) / sizeof(actions[0]) == ImportGameRow);
        content.text = names[static_cast<NSUInteger>(indexPath.row)];
        cell.contentConfiguration = content;
        UISwitch* toggle = [[UISwitch alloc] init];
        toggle.on = states[indexPath.row];
        toggle.onTintColor = AccentColor();
        [toggle addTarget:self action:actions[indexPath.row] forControlEvents:UIControlEventValueChanged];
        cell.accessoryView = toggle;
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
        cell.backgroundColor = PanelColor();
        return cell;
    }
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"game" forIndexPath:indexPath];
    UIListContentConfiguration* content = [UIListContentConfiguration subtitleCellConfiguration];
    content.textProperties.color = UIColor.whiteColor;
    content.textProperties.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    content.secondaryTextProperties.color = SilverColor();
    content.imageProperties.maximumSize = CGSizeMake(52, 52);
    content.imageProperties.reservedLayoutSize = CGSizeMake(52, 52);
    content.imageProperties.cornerRadius = 10;
    cell.backgroundColor = PanelColor();
    if (self.games.count == 0) {
        content.text = @"还没有游戏";
        NSString* tweaks = LiveContainerTweaks();
        content.secondaryText = tweaks ? [NSString stringWithFormat:@"用 RxProbe 在 LiveContainer 里转换一个游戏，然后在 LiveContainer 的 app 列表里重新打开 RecompileX。\n游戏库文件夹：%@", tweaks]
                                       : @"用 RxProbe 转换一个游戏，然后安装它生成的 RecompileX IPA。\n游戏库文件夹：没找到，请用下方的「添加游戏库文件…」。";
        content.image = [UIImage systemImageNamed:@"square.stack.3d.up"];
        content.imageProperties.tintColor = SilverColor();
        cell.contentConfiguration = content;
        cell.accessoryType = UITableViewCellAccessoryNone;
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
        return cell;
    }
    RxGame* game = self.games[static_cast<NSUInteger>(indexPath.row)];
    content.text = [game displayTitle];
    NSString* titleId = game.titleId ?: @"Game.dylib";
    content.secondaryText = game.data ? [NSString stringWithFormat:@"%@  ·  就绪", titleId]
                                      : [NSString stringWithFormat:@"%@  ·  请把游戏文件夹放进 Documents", titleId];
    content.image = [game icon] ?: [UIImage systemImageNamed:@"gamecontroller.fill"];
    content.imageProperties.tintColor = AccentColor();
    cell.contentConfiguration = content;
    cell.accessoryType = game.data ? UITableViewCellAccessoryDisclosureIndicator : UITableViewCellAccessoryNone;
    cell.selectionStyle = game.data ? UITableViewCellSelectionStyleDefault : UITableViewCellSelectionStyleNone;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    if (indexPath.section == 1 && indexPath.row == ImportGameRow) {
        UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeData] asCopy:NO];
        picker.delegate = self;
        [self presentViewController:picker animated:YES completion:nil];
        return;
    }
    if (indexPath.section != 0 || self.games.count == 0) return;
    RxGame* game = self.games[static_cast<NSUInteger>(indexPath.row)];
    if (game.data == nil) {
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:[game displayTitle]
            message:@"在「文件」app 里把本游戏的文件夹（含 eboot.bin 和 sce_sys 的那个）拷进 RecompileX 的 Documents 文件夹，然后下拉刷新。"
            preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        [self presentViewController:alert animated:YES completion:nil];
        return;
    }
    if (self.launch) self.launch(game);
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    [self importLibraryAtURL:urls.firstObject];
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
    (void)controller;
}

- (void)showImportMessage:(NSString*)message {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(0.6 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"添加游戏库文件" message:message preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        [self presentViewController:alert animated:YES completion:nil];
    });
}

- (void)importLibraryAtURL:(NSURL*)url {
    if (url == nil) return;
    NSString* name = url.lastPathComponent;
    if ([name hasPrefix:FileGamePrefix]) name = [name substringFromIndex:FileGamePrefix.length];
    else if ([name hasPrefix:@"Game-"]) name = [name substringFromIndex:5];
    for (NSString* suffix in @[FileGameSuffix, @".dylib", @".disabled"]) {
        if (![name hasSuffix:suffix]) continue;
        name = [name substringToIndex:name.length - suffix.length];
        break;
    }
    if (!ValidTitleId(name)) {
        [self showImportMessage:@"无法从这个文件名认出游戏。请把文件改名为「游戏ID.dylib」（例如 PPSA23372.dylib）再选一次。"];
        return;
    }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSFileManager* files = [NSFileManager defaultManager];
        NSString* target = [NSBundle.mainBundle.privateFrameworksPath stringByAppendingPathComponent:[NSString stringWithFormat:@"Game-%@.dylib", name]];
        NSString* staging = [target stringByAppendingString:@".part"];
        NSString* metadata = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:[NSString stringWithFormat:@"RxGame-%@.json", name]];
        NSString* message = nil;
        @autoreleasepool {
            [files removeItemAtPath:staging error:nil];
            NSError* error = nil;
            const BOOL accessed = [url startAccessingSecurityScopedResource];
            BOOL done = [files copyItemAtPath:url.path toPath:staging error:&error];
            if (accessed) [url stopAccessingSecurityScopedResource];
            if (done) {
                [files removeItemAtPath:target error:nil];
                done = [files moveItemAtPath:staging toPath:target error:&error];
            }
            if (done) {
                NSDictionary* json = @{@"titleId": name, @"title": name, @"library": target.lastPathComponent};
                NSData* data = [NSJSONSerialization dataWithJSONObject:json options:0 error:nil];
                done = [data writeToFile:metadata atomically:YES];
                if (!done) error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:@{NSLocalizedDescriptionKey: @"无法写入标题信息文件"}];
            }
            if (!done) {
                [files removeItemAtPath:staging error:nil];
                message = [NSString stringWithFormat:@"没有添加成功：%@", error.localizedDescription ?: @"未知错误"];
            } else {
                message = [NSString stringWithFormat:@"已添加 %@。\n第一次使用要先签名：回到 LiveContainer，在 App 列表打开 RecompileX 的设置，点「强制重新签名」，等它转完，再从列表重新打开 RecompileX。", name];
            }
        }
        Report([NSString stringWithFormat:@"import Game-%@.dylib: %@", name, message]);
        dispatch_async(dispatch_get_main_queue(), ^{
            [self reload];
            [self showImportMessage:message];
        });
    });
}

- (UISwipeActionsConfiguration*)tableView:(UITableView*)tableView trailingSwipeActionsConfigurationForRowAtIndexPath:(NSIndexPath*)indexPath {
    if (indexPath.section != 0 || self.games.count == 0) return nil;
    RxGame* game = self.games[static_cast<NSUInteger>(indexPath.row)];
    UIContextualAction* remove = [UIContextualAction contextualActionWithStyle:UIContextualActionStyleDestructive title:@"移除"
        handler:^(UIContextualAction*, UIView*, void (^done)(BOOL)) {
            [self confirmRemove:game];
            done(YES);
        }];
    __weak RxLibraryController* weakSelf = self;
    UIContextualAction* settings = game.data ? [UIContextualAction contextualActionWithStyle:UIContextualActionStyleNormal title:@"设置"
        handler:^(UIContextualAction*, UIView*, void (^done)(BOOL)) {
            [weakSelf showLauncherSettings:game];
            done(YES);
        }] : nil;
    UISwipeActionsConfiguration* actions = [UISwipeActionsConfiguration configurationWithActions:game.data ? @[settings, remove] : @[remove]];
    actions.performsFirstActionWithFullSwipe = NO;
    return actions;
}

- (UIContextMenuConfiguration*)tableView:(UITableView*)tableView contextMenuConfigurationForRowAtIndexPath:(NSIndexPath*)indexPath point:(CGPoint)point {
    if (indexPath.section != 0 || self.games.count == 0) return nil;
    RxGame* game = self.games[static_cast<NSUInteger>(indexPath.row)];
    if (game.data == nil) return nil;
    __weak RxLibraryController* weakSelf = self;
    UIAction* settings = [UIAction actionWithTitle:@"启动前设置" image:nil identifier:nil handler:^(UIAction*) { [weakSelf showLauncherSettings:game]; }];
    return [UIContextMenuConfiguration configurationWithIdentifier:nil previewProvider:nil
        actionProvider:^UIMenu*(NSArray<UIMenuElement*>*) { return [UIMenu menuWithTitle:[game displayTitle] children:@[settings]]; }];
}

- (void)showLauncherSettings:(RxGame*)game {
    __weak RxLibraryController* weakSelf = self;
    NSString* failure = nil;
    NSString* root = [RxLibrary prepareRootForGame:game error:&failure];
    if (root == nil) Report(failure);
    RXLauncherSettingsViewController* page = [[RXLauncherSettingsViewController alloc] initWithTitleId:game.titleId name:[game displayTitle] root:root];
    page.launch = ^{ if (weakSelf.launch) weakSelf.launch(game); };
    UINavigationController* navigation = [[UINavigationController alloc] initWithRootViewController:page];
    navigation.modalPresentationStyle = UIModalPresentationFullScreen;
    [self presentViewController:navigation animated:YES completion:nil];
}

- (void)confirmRemove:(RxGame*)game {
    UIAlertController* sheet = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"移除 %@？", [game displayTitle]]
        message:@"移除游戏会保留它在 Documents 里的文件夹和存档，再次添加即可原样恢复。连文件一起移除会删除游戏文件夹和 RecompileX 文件夹（存档在里面）。"
        preferredStyle:UIAlertControllerStyleActionSheet];
    [sheet addAction:[UIAlertAction actionWithTitle:@"移除游戏" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [self removeGame:game withFiles:NO];
    }]];
    if (game.data || game.titleId) {
        [sheet addAction:[UIAlertAction actionWithTitle:@"移除游戏及其文件" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
            [self removeGame:game withFiles:YES];
        }]];
    }
    [sheet addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    sheet.popoverPresentationController.sourceView = self.view;
    sheet.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
    [self presentViewController:sheet animated:YES completion:nil];
}

- (void)removeGame:(RxGame*)game withFiles:(BOOL)withFiles {
    BOOL hidden = NO;
    NSString* failure = nil;
    const BOOL removed = [RxLibrary removeGame:game withFiles:withFiles hidden:&hidden error:&failure];
    Report([NSString stringWithFormat:@"remove %@: %@%@", game.titleId ?: @"Game.dylib", removed ? (hidden ? @"hidden" : @"removed") : @"failed",
        failure ? [@" " stringByAppendingString:failure] : @""]);
    [self reload];
    NSString* message = failure;
    if (removed && hidden)
        message = @"这个 RecompileX 无法修改自身文件，所以只在游戏库里隐藏了该游戏。它的代码仍占用 app 内空间。重新转换该游戏即可再次显示。";
    if (message == nil) return;
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:[game displayTitle] message:message preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (void)toggleDiagnostics:(UISwitch*)toggle {
    [RxDiagnostics setEnabled:toggle.on];
}

- (void)toggleDrawThreads:(UISwitch*)toggle {
    [RxDrawThreads setEnabled:toggle.on];
}

- (void)toggleGraphicsPasses:(UISwitch*)toggle {
    [RxGraphicsPasses setEnabled:toggle.on];
}

- (void)toggleDisplayRate:(UISwitch*)toggle {
    [RxDisplayRate setEnabled:toggle.on];
}

- (void)toggleShaderMath:(UISwitch*)toggle {
    [RxShaderMath setEnabled:toggle.on];
}

@end

@interface RxButtonTargetController : UITableViewController
@property(nonatomic, copy) NSString* profilePath;
@property(nonatomic, assign) NSInteger buttonIndex;
@property(nonatomic, assign) NSInteger current;
@property(nonatomic, assign) BOOL customized;
@end

@implementation RxButtonTargetController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"target"];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return 2;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return section == 0 ? static_cast<NSInteger>(rx::player::PadButtons.size() + 1) : 1;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    if (section != 0) return nil;
    const auto index = static_cast<std::size_t>(self.buttonIndex);
    return [NSString stringWithFormat:@"%@ 发送的按键", index < rx::player::ControllerButtons.size() ? ButtonLabel(index) : @"按键"];
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    return section == 0 ? nil : @"恢复默认会从配置文件里删掉该按键的那一行，改用共享文件或内置的默认分配。";
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"target" forIndexPath:indexPath];
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    cell.accessoryType = UITableViewCellAccessoryNone;
    if (indexPath.section == 1) {
        content.text = @"恢复默认";
        content.textProperties.color = UIColor.systemRedColor;
        if (!self.customized) cell.accessoryType = UITableViewCellAccessoryCheckmark;
    } else if (indexPath.row == static_cast<NSInteger>(rx::player::NoneTargetIndex)) {
        content.text = @"无（关闭该按键）";
        if (indexPath.row == self.current) cell.accessoryType = UITableViewCellAccessoryCheckmark;
    } else {
        content.text = InputText(rx::player::PadButtonLabels[static_cast<std::size_t>(indexPath.row)]);
        if (indexPath.row == self.current) cell.accessoryType = UITableViewCellAccessoryCheckmark;
    }
    cell.contentConfiguration = content;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const bool restore = indexPath.section == 1;
    const auto row = static_cast<std::size_t>(indexPath.row);
    const auto index = static_cast<std::size_t>(self.buttonIndex);
    if (index >= rx::player::ControllerButtons.size() || (!restore && row > rx::player::NoneTargetIndex)) return;
    const auto target = restore ? std::string_view{} : row == rx::player::NoneTargetIndex ? rx::player::NoneTarget : rx::player::PadButtons[row];
    const auto button = rx::player::ControllerButtons[index];
    const rx::player::InputProfile profile(ReadFileBytes(self.profilePath));
    const auto blocked = profile.SaveBlockedReason();
    if (!blocked.empty()) {
        Report([NSString stringWithFormat:@"button settings: save blocked (%@)", InputText(blocked)]);
        ShowUnsavedAlert(self, [NSString stringWithFormat:@"无法保存按键设置：%@", InputText(blocked)]);
        return;
    }
    NSString* failure = WriteFileAtomically(self.profilePath, profile.WithAssignment(button, target));
    if (failure != nil) {
        Report([NSString stringWithFormat:@"button settings: %@", failure]);
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"未保存" message:failure preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        AnchorPopover(alert, self.view);
        [self presentViewController:alert animated:YES completion:nil];
        return;
    }
    Report([NSString stringWithFormat:@"button settings: %@ = %@", InputText(button), target.empty() ? @"default" : InputText(target)]);
    [self.navigationController popViewControllerAnimated:YES];
}

@end

NSString* DeadzoneSummary(const rx::player::InputProfile& profile) {
    NSString* text = @"";
    for (std::size_t stick = 0; stick < rx::player::StickDeadzoneNames.size(); ++stick) {
        const auto assignment = profile.StickDeadzone(stick);
        NSString* value = @"默认";
        if (assignment.present) {
            if (assignment.valid) value = [NSString stringWithFormat:@"%d%%", assignment.percent];
            else value = @"无效";
        }
        if (stick != 0) text = [text stringByAppendingString:@"，"];
        text = [text stringByAppendingString:[NSString stringWithFormat:@"%@ %@", InputText(rx::player::StickDeadzoneLabels[stick]), value]];
    }
    return text;
}

NSString* ChordStatus(const rx::player::InputProfile& profile) {
    std::size_t counted = 0;
    bool invalid = false;
    for (std::size_t action = 0; action < rx::player::ChordActionNames.size(); ++action) {
        const auto chord = profile.Chord(action);
        if (!chord.present) continue;
        if (chord.value.valid) ++counted;
        else invalid = true;
    }
    if (invalid) return @"有无效的组合键行";
    if (counted == 0) return @"未设置";
    return [NSString stringWithFormat:@"已设置 %lu 组", static_cast<unsigned long>(counted)];
}

NSString* ChordButtonsText(const rx::player::InputProfile& profile, std::size_t action) {
    const auto chord = profile.Chord(action);
    if (!chord.present) return @"未设置";
    if (!chord.value.valid) return @"无效";
    NSString* text = @"";
    for (std::size_t index = 0; index < rx::player::PadButtons.size(); ++index) {
        if ((chord.value.bits & rx::player::PadButtonBit(index)) == 0) continue;
        if (text.length != 0) text = [text stringByAppendingString:@" + "];
        text = [text stringByAppendingString:InputText(rx::player::PadButtonLabels[index])];
    }
    return text;
}

@interface RxStickDeadzoneController : UITableViewController
@property(nonatomic, copy) NSString* profilePath;
@property(nonatomic, copy) NSString* sharedPath;
@property(nonatomic, copy) NSString* fileDescription;
@property(nonatomic, strong) NSData* profileData;
@property(nonatomic, strong) NSData* sharedData;
@end

@implementation RxStickDeadzoneController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"摇杆死区";
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"deadzone"];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    self.profileData = [NSData dataWithContentsOfFile:self.profilePath];
    self.sharedData = [NSData dataWithContentsOfFile:self.sharedPath];
    [self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return static_cast<NSInteger>(rx::player::StickDeadzoneNames.size());
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return static_cast<NSInteger>(rx::player::StickDeadzoneLevels.size());
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    return InputText(rx::player::StickDeadzoneLabels[static_cast<std::size_t>(section)]);
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    if (section + 1 < static_cast<NSInteger>(rx::player::StickDeadzoneNames.size())) return nil;
    return [NSString stringWithFormat:@"死区是摇杆读作未推动的行程范围，调大可减轻漂移。保存到 %@，运行中的游戏会在一两秒内应用更改。", self.fileDescription];
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    const auto stick = static_cast<std::size_t>(indexPath.section);
    const int level = rx::player::StickDeadzoneLevels[static_cast<std::size_t>(indexPath.row)];
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"deadzone" forIndexPath:indexPath];
    const rx::player::InputProfile profile(DataBytes(self.profileData));
    const auto assignment = profile.StickDeadzone(stick);
    const rx::player::InputProfile shared(DataBytes(self.sharedData));
    const auto inherited = assignment.present ? rx::player::StickDeadzoneAssignment{} : shared.StickDeadzone(stick);
    const bool fromShared = inherited.present && inherited.valid;
    const int current = assignment.present && assignment.valid ? assignment.percent : fromShared ? inherited.percent : 0;
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    if (level == 0) content.text = @"0（默认）";
    else content.text = [NSString stringWithFormat:@"%d%%", level];
    cell.accessoryType = (!assignment.present || assignment.valid) && current == level ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
    if (assignment.present && !assignment.valid) content.secondaryText = @"文件里的这一行无效";
    else if (fromShared && current == level) content.secondaryText = @"（共享文件）";
    cell.contentConfiguration = content;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const auto stick = static_cast<std::size_t>(indexPath.section);
    const auto level = static_cast<std::size_t>(indexPath.row);
    if (stick >= rx::player::StickDeadzoneNames.size() || level >= rx::player::StickDeadzoneLevels.size()) return;
    const int percent = rx::player::StickDeadzoneLevels[level];
    const rx::player::InputProfile profile(ReadFileBytes(self.profilePath));
    const auto blocked = profile.SaveBlockedReason();
    if (!blocked.empty()) {
        Report([NSString stringWithFormat:@"stick deadzone: save blocked (%@)", InputText(blocked)]);
        ShowUnsavedAlert(self, [NSString stringWithFormat:@"无法保存摇杆死区：%@", InputText(blocked)]);
        return;
    }
    NSString* failure = WriteFileAtomically(self.profilePath, profile.WithStickDeadzone(stick, percent));
    if (failure != nil) {
        Report([NSString stringWithFormat:@"stick deadzone: %@", failure]);
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"未保存" message:failure preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        AnchorPopover(alert, self.view);
        [self presentViewController:alert animated:YES completion:nil];
        return;
    }
    Report([NSString stringWithFormat:@"stick deadzone: %@ = %d", InputText(rx::player::StickDeadzoneNames[stick]), percent]);
    self.profileData = [NSData dataWithContentsOfFile:self.profilePath];
    [self.tableView reloadData];
}

@end

@interface RxChordEditController : UITableViewController
@property(nonatomic, copy) NSString* profilePath;
@property(nonatomic, assign) NSInteger action;
@property(nonatomic, assign) std::size_t selected;
@end

@implementation RxChordEditController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = [NSString stringWithFormat:@"%@的组合键", InputText(rx::player::ChordActionLabels[static_cast<std::size_t>(self.action)])];
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"chordButton"];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    const rx::player::InputProfile profile(ReadFileBytes(self.profilePath));
    self.selected = profile.Chord(static_cast<std::size_t>(self.action)).value.bits;
    [self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return 2;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return section == 0 ? static_cast<NSInteger>(rx::player::PadButtons.size()) : 1;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    return section == 0 ? @"同时按住的手柄键" : nil;
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    if (section == 0) return @"至少勾选 2 个键才会生效，少于 2 个等于没有设置。点选后立即保存，运行中的游戏会在一两秒内应用。";
    return @"清除会删掉这个功能的组合键行。";
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"chordButton" forIndexPath:indexPath];
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    cell.accessoryType = UITableViewCellAccessoryNone;
    if (indexPath.section != 0) {
        content.text = @"清除";
        content.textProperties.color = UIColor.systemRedColor;
    } else {
        const auto index = static_cast<std::size_t>(indexPath.row);
        content.text = InputText(rx::player::PadButtonLabels[index]);
        if ((self.selected & rx::player::PadButtonBit(index)) != 0) cell.accessoryType = UITableViewCellAccessoryCheckmark;
    }
    cell.contentConfiguration = content;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const auto action = static_cast<std::size_t>(self.action);
    if (action >= rx::player::ChordActionNames.size()) return;
    if (indexPath.section == 0) {
        if (static_cast<std::size_t>(indexPath.row) >= rx::player::PadButtons.size()) return;
        self.selected ^= rx::player::PadButtonBit(static_cast<std::size_t>(indexPath.row));
    } else {
        self.selected = 0;
    }
    const rx::player::InputProfile profile(ReadFileBytes(self.profilePath));
    const auto blocked = profile.SaveBlockedReason();
    if (!blocked.empty()) {
        self.selected = profile.Chord(action).value.bits;
        Report([NSString stringWithFormat:@"pad chord: save blocked (%@)", InputText(blocked)]);
        ShowUnsavedAlert(self, [NSString stringWithFormat:@"无法保存组合键：%@", InputText(blocked)]);
        return;
    }
    NSString* failure = WriteFileAtomically(self.profilePath, profile.WithChord(action, static_cast<rx::player::ChordMask>(self.selected)));
    if (failure != nil) {
        self.selected = profile.Chord(action).value.bits;
        Report([NSString stringWithFormat:@"pad chord: %@", failure]);
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"未保存" message:failure preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        AnchorPopover(alert, self.view);
        [self presentViewController:alert animated:YES completion:nil];
        return;
    }
    Report([NSString stringWithFormat:@"pad chord: %@ bits = %lu", InputText(rx::player::ChordActionNames[action]), static_cast<unsigned long>(self.selected)]);
    [self.tableView reloadData];
}

@end

@interface RxChordListController : UITableViewController
@property(nonatomic, copy) NSString* profilePath;
@property(nonatomic, copy) NSString* fileDescription;
@property(nonatomic, strong) NSData* profileData;
@end

@implementation RxChordListController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"组合键";
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"chord"];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    self.profileData = [NSData dataWithContentsOfFile:self.profilePath];
    [self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return 2;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return section == 0 ? static_cast<NSInteger>(rx::player::ChordActionNames.size()) : 1;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    return section == 0 ? @"同时按住一组手柄键时触发的功能" : nil;
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    if (section == 0) return @"全部按住时触发一次，参与的手柄键仍会照常传入游戏，只在第一个手柄上判定。";
    return [NSString stringWithFormat:@"恢复默认会删掉上面这些功能在本文件里的全部组合键行，其它行不动。保存到 %@，运行中的游戏会在一两秒内应用更改。", self.fileDescription];
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"chord" forIndexPath:indexPath];
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    cell.accessoryType = UITableViewCellAccessoryNone;
    if (indexPath.section != 0) {
        content.text = @"恢复默认";
        content.textProperties.color = UIColor.systemRedColor;
    } else {
        const auto action = static_cast<std::size_t>(indexPath.row);
        const rx::player::InputProfile profile(DataBytes(self.profileData));
        content.text = [NSString stringWithFormat:@"%lu. %@", static_cast<unsigned long>(action + 1), InputText(rx::player::ChordActionLabels[action])];
        content.secondaryText = ChordButtonsText(profile, action);
        cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    }
    cell.contentConfiguration = content;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const auto action = static_cast<std::size_t>(indexPath.row);
    if (action >= rx::player::ChordActionNames.size()) return;
    if (indexPath.section == 0) {
        RxChordEditController* editor = [[RxChordEditController alloc] init];
        editor.profilePath = self.profilePath;
        editor.action = static_cast<NSInteger>(action);
        [self.navigationController pushViewController:editor animated:YES];
        return;
    }
    const rx::player::InputProfile profile(ReadFileBytes(self.profilePath));
    const auto blocked = profile.SaveBlockedReason();
    if (!blocked.empty()) {
        Report([NSString stringWithFormat:@"pad chords: save blocked (%@)", InputText(blocked)]);
        ShowUnsavedAlert(self, [NSString stringWithFormat:@"无法恢复默认：%@", InputText(blocked)]);
        return;
    }
    NSString* failure = WriteFileAtomically(self.profilePath, profile.WithoutChords());
    if (failure != nil) {
        Report([NSString stringWithFormat:@"pad chords: %@", failure]);
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"未保存" message:failure preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleCancel handler:nil]];
        AnchorPopover(alert, self.view);
        [self presentViewController:alert animated:YES completion:nil];
        return;
    }
    Report(@"pad chords: restored default");
    self.profileData = [NSData dataWithContentsOfFile:self.profilePath];
    [self.tableView reloadData];
}

@end

@interface RxButtonListController : UITableViewController
@property(nonatomic, copy) NSString* profilePath;
@property(nonatomic, copy) NSString* sharedPath;
@property(nonatomic, copy) NSString* fileDescription;
@property(nonatomic, strong) NSData* profileData;
@property(nonatomic, strong) NSData* sharedData;
@property(nonatomic, copy) void (^done)(void);
@end

@interface RxButtonListController () {
    rx::player::ReadPadMappingStatus _readStatus;
    PadMappingStatus::Snapshot _status;
    std::uint64_t _seenPresses;
    bool _statusSeen;
    NSTimer* _statusTimer;
}
@end

@implementation RxButtonListController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"按键设置";
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(finish)];
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"button"];
    _readStatus = reinterpret_cast<rx::player::ReadPadMappingStatus>(dlsym(RTLD_DEFAULT, "PadMappingStatus_nid_no_patch"));
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    self.profileData = [NSData dataWithContentsOfFile:self.profilePath];
    self.sharedData = [NSData dataWithContentsOfFile:self.sharedPath];
    _statusSeen = false;
    [self readStatus];
    [self.tableView reloadData];
    if (_statusTimer == nil) {
        _statusTimer = [NSTimer timerWithTimeInterval:0.2 target:self selector:@selector(readStatus) userInfo:nil repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:_statusTimer forMode:NSRunLoopCommonModes];
    }
}

- (void)viewWillDisappear:(BOOL)animated {
    [super viewWillDisappear:animated];
    [_statusTimer invalidate];
    _statusTimer = nil;
}

- (void)readStatus {
    if (_readStatus == nullptr) return;
    PadMappingStatus::Snapshot status{};
    _readStatus(&status);
    const bool first = !_statusSeen;
    const bool pressed = !first && status.presses != _seenPresses;
    const bool controllersChanged = !rx::player::SamePage(status, _status);
    _status = status;
    _statusSeen = true;
    _seenPresses = status.presses;
    if (!first && controllersChanged) [self.tableView reloadData];
    if (!pressed) return;
    const auto index = rx::player::PressedButton(status);
    if (index >= rx::player::ControllerButtons.size() || rx::player::RowGreyed(rx::player::PaddlePageOf(status), index)) return;
    NSIndexPath* path = [NSIndexPath indexPathForRow:static_cast<NSInteger>(index) inSection:0];
    [self.tableView selectRowAtIndexPath:path animated:NO scrollPosition:UITableViewScrollPositionNone];
    [self.tableView scrollToRowAtIndexPath:path atScrollPosition:UITableViewScrollPositionNone animated:YES];
    Report([NSString stringWithFormat:@"button settings: pressed %@, row %lu highlighted", InputText(rx::player::ControllerButtons[index]), static_cast<unsigned long>(index)]);
}

- (NSString*)statusFooter {
    if (_readStatus == nullptr) return @"";
    const rx::player::PaddlePage page = rx::player::PaddlePageOf(_status);
    NSString* text = nil;
    if (page.slot < 0) {
        text = @"当前手柄：没有连接手柄，背键这几行不能改。\n";
    } else {
        NSString* name = [NSString stringWithUTF8String:_status.names[static_cast<std::size_t>(page.slot)]] ?: @"手柄";
        if (page.paddles == 0) text = [NSString stringWithFormat:@"当前手柄：%@，没有背键，背键这几行不能改。\n", name];
        else text = [NSString stringWithFormat:@"当前手柄：%@，有 %@。在手柄上按一下任意键（含背键），这一页会选中对应的那一行；只用来定位，不改设置。\n", name, InputText(rx::player::PaddleNames(page.paddles))];
    }
    if (rx::player::ConnectedControllers(_status) > 1) text = [text stringByAppendingString:@"连着几个手柄时，按哪个手柄的键，这一页就跟哪个手柄。\n"];
    return [text stringByAppendingString:@"置灰的行不能改，以前保存的设置会留着。\n\n"];
}

- (void)finish {
    __weak RxButtonListController* weakSelf = self;
    [weakSelf dismissViewControllerAnimated:YES completion:^{
        if (weakSelf.done) weakSelf.done();
    }];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return 2;
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return section == 0 ? static_cast<NSInteger>(rx::player::ControllerButtons.size()) : 2;
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    return section == 0 ? @"手柄按键及其发送的 PlayStation 按键" : @"摇杆与组合键";
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    if (section != 0) return nil;
    return [NSString stringWithFormat:@"保存到 %@。运行中的游戏会在一两秒内应用更改。\n\n%@背键在哪：括号里「/」前面是 Switch 2 Pro 手柄上的位置，后面是四背键手柄（如 Xbox Elite 2）上的位置；写「仅四背键手柄」的行，Switch 2 Pro 手柄没有。"
                     @"Switch 2 Pro 手柄：背键 1 = 左背键 GL，背键 2 = 右背键 GR，没有背键 3、4。"
                     @"四背键手柄（如 Xbox Elite 2）：背键 1 = 右上，背键 2 = 左上，背键 3 = 右下，背键 4 = 左下。"
                     @"其它手柄的背键对应哪个编号没有查到，以按键映射页的实际反应为准。手柄没有背键时，背键这几行按了没反应。"
                     @"Misc 1 = Switch 2 Pro 手柄的 Capture 键、Xbox 的 Share 键。", self.fileDescription, [self statusFooter]];
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"button" forIndexPath:indexPath];
    const rx::player::InputProfile profile(DataBytes(self.profileData));
    const rx::player::InputProfile shared(DataBytes(self.sharedData));
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    if (indexPath.section != 0) {
        if (indexPath.row == 0) {
            content.text = @"摇杆死区";
            content.secondaryText = DeadzoneSummary(profile);
        } else {
            content.text = @"组合键";
            content.secondaryText = ChordStatus(profile);
        }
    } else {
        const auto index = static_cast<std::size_t>(indexPath.row);
        content.text = ButtonLabel(index);
        content.textProperties.numberOfLines = 0;
        content.secondaryText = TargetText(profile, shared, index);
        const rx::player::PaddlePage page = rx::player::PaddlePageOf(_status);
        if (_readStatus != nullptr && rx::player::RowGreyed(page, index)) {
            content.textProperties.color = UIColor.systemGrayColor;
            content.secondaryTextProperties.color = UIColor.systemGrayColor;
            content.secondaryText = page.slot < 0 ? @"未连接手柄" : @"当前手柄没有这个背键";
        }
    }
    cell.contentConfiguration = content;
    cell.selectionStyle = UITableViewCellSelectionStyleDefault;
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    if (indexPath.section == 0 && _readStatus != nullptr && rx::player::RowGreyed(rx::player::PaddlePageOf(_status), static_cast<std::size_t>(indexPath.row))) {
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
        cell.accessoryType = UITableViewCellAccessoryNone;
    }
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const auto index = static_cast<std::size_t>(indexPath.row);
    if (indexPath.section != 0) {
        UIViewController* page = nil;
        if (index == 0) {
            RxStickDeadzoneController* deadzones = [[RxStickDeadzoneController alloc] init];
            deadzones.profilePath = self.profilePath;
            deadzones.sharedPath = self.sharedPath;
            deadzones.fileDescription = self.fileDescription;
            page = deadzones;
        } else if (index == 1) {
            RxChordListController* chords = [[RxChordListController alloc] init];
            chords.profilePath = self.profilePath;
            chords.fileDescription = self.fileDescription;
            page = chords;
        }
        if (page != nil) [self.navigationController pushViewController:page animated:YES];
        return;
    }
    if (index >= rx::player::ControllerButtons.size()) return;
    if (_readStatus != nullptr && rx::player::RowGreyed(rx::player::PaddlePageOf(_status), index)) return;
    const rx::player::InputProfile profile(DataBytes(self.profileData));
    const rx::player::InputProfile shared(DataBytes(self.sharedData));
    const auto button = rx::player::ControllerButtons[index];
    const auto effective = profile.Effective(button, shared);
    RxButtonTargetController* targets = [[RxButtonTargetController alloc] init];
    targets.title = ButtonLabel(index);
    targets.profilePath = self.profilePath;
    targets.buttonIndex = static_cast<NSInteger>(index);
    targets.current = effective.target.empty() ? NSNotFound : static_cast<NSInteger>(rx::player::TargetIndex(effective.target));
    targets.customized = profile.Assignment(button).present;
    [self.navigationController pushViewController:targets animated:YES];
}

@end

@interface RxViewportAdjustController : UIViewController <UIGestureRecognizerDelegate>
@property(nonatomic, strong) UILabel* hint;
@property(nonatomic, strong) UIButton* resetButton;
@property(nonatomic, strong) UIButton* doneButton;
@property(nonatomic, assign) CGPoint lastTranslation;
@property(nonatomic, copy) void (^dragged)(double dx, double dy);
@property(nonatomic, copy) void (^zoomed)(double factor);
@property(nonatomic, copy) void (^zoomEnded)(void);
@property(nonatomic, copy) void (^finished)(void);
@property(nonatomic, copy) void (^reset)(void);
@end

@implementation RxViewportAdjustController

- (UIButton*)buttonTitled:(NSString*)title action:(SEL)action {
    UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
    [button setTitle:title forState:UIControlStateNormal];
    button.titleLabel.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    button.tintColor = UIColor.whiteColor;
    button.backgroundColor = [UIColor colorWithWhite:0 alpha:0.72];
    button.layer.cornerRadius = 12;
    button.clipsToBounds = YES;
    [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:button];
    return button;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.clearColor;
    self.view.multipleTouchEnabled = YES;
    self.hint = [[UILabel alloc] init];
    self.hint.text = @"拖移画面，捏合缩放";
    self.hint.textColor = UIColor.whiteColor;
    self.hint.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    self.hint.textAlignment = NSTextAlignmentCenter;
    self.hint.backgroundColor = [UIColor colorWithWhite:0 alpha:0.72];
    self.hint.layer.cornerRadius = 12;
    self.hint.clipsToBounds = YES;
    [self.view addSubview:self.hint];
    [self performSelector:@selector(hideHint) withObject:nil afterDelay:4.0];
    self.resetButton = [self buttonTitled:@"恢复默认" action:@selector(resetTapped)];
    self.doneButton = [self buttonTitled:@"完成" action:@selector(doneTapped)];
    UIPanGestureRecognizer* pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(panned:)];
    pan.delegate = self;
    [self.view addGestureRecognizer:pan];
    UIPinchGestureRecognizer* pinch = [[UIPinchGestureRecognizer alloc] initWithTarget:self action:@selector(pinched:)];
    pinch.delegate = self;
    [self.view addGestureRecognizer:pinch];
}

- (void)hideHint {
    self.hint.hidden = YES;
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const CGRect bounds = self.view.bounds;
    const UIEdgeInsets safe = self.view.safeAreaInsets;
    self.hint.frame = CGRectMake(std::floor(bounds.size.width / 2 - 130), ceil(safe.top) + 12, 260, 40);
    const CGFloat barY = bounds.size.height - safe.bottom - 56;
    self.resetButton.frame = CGRectMake(24, barY, 160, 44);
    self.doneButton.frame = CGRectMake(bounds.size.width - 184, barY, 160, 44);
}

- (void)panned:(UIPanGestureRecognizer*)pan {
    const CGPoint translation = [pan translationInView:self.view];
    if (pan.state == UIGestureRecognizerStateBegan) self.lastTranslation = CGPointZero;
    const double dx = translation.x - self.lastTranslation.x;
    const double dy = translation.y - self.lastTranslation.y;
    self.lastTranslation = translation;
    if (pan.state == UIGestureRecognizerStateChanged && self.dragged) self.dragged(dx, dy);
}

- (void)pinched:(UIPinchGestureRecognizer*)pinch {
    if (self.zoomed) self.zoomed(pinch.scale);
    if ((pinch.state == UIGestureRecognizerStateEnded || pinch.state == UIGestureRecognizerStateCancelled) && self.zoomEnded) self.zoomEnded();
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer*)other {
    return YES;
}

- (void)doneTapped {
    if (self.finished) self.finished();
}

- (void)resetTapped {
    if (self.reset) self.reset();
}

@end

@interface RxPlayerDelegate : UIResponder <UIApplicationDelegate, UIGestureRecognizerDelegate, UIPopoverPresentationControllerDelegate>
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) UILabel* status;
@property(nonatomic, strong) RxGame* game;
@property(nonatomic, strong) RxDiagnostics* diagnostics;
@property(nonatomic, strong) RxBuildNotice* buildNotice;
@property(nonatomic, strong) RxDisplayRate* displayRate;
@property(nonatomic, strong) UIWindow* menuWindow;
@property(nonatomic, strong) RxGearMenu* gearMenu;
@property(nonatomic, strong) NSHashTable<UIWindow*>* watchedWindows;
@property(nonatomic, strong) UIView* displayParent;
@property(nonatomic, strong) UIView* displayMetal;
@property(nonatomic, strong) UIView* displayBackdrop;
@property(nonatomic, copy) NSString* displayReport;
@property(nonatomic, assign) NSInteger displayAttempts;
@property(nonatomic, strong) UIWindow* adjustWindow;
@property(nonatomic, strong) RxViewportAdjustController* adjustController;
@property(nonatomic, assign) BOOL adjusting;
@property(nonatomic, assign) rx::player::DisplayMode previewMode;
@property(nonatomic, assign) double previewZoom;
@property(nonatomic, assign) rx::player::ViewportOffset previewOffset;
@property(nonatomic, assign) double pinchBase;
@property(nonatomic, assign) BOOL pinching;
@property(nonatomic, strong) dispatch_source_t memoryPressure;
@property(nonatomic, strong) dispatch_source_t threadReports;
@end

@implementation RxPlayerDelegate

- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options {
    CountPresentedFrames();
    self.watchedWindows = [NSHashTable weakObjectsHashTable];
    self.diagnostics = [[RxDiagnostics alloc] init];
    self.buildNotice = [[RxBuildNotice alloc] init];
    self.displayRate = [[RxDisplayRate alloc] init];
    UIWindowScene* scene = ActiveWindowScene();
    self.window = scene ? [[UIWindow alloc] initWithWindowScene:scene] : [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    self.window.tintColor = AccentColor();
    RxLibraryController* library = [[RxLibraryController alloc] init];
    __weak RxPlayerDelegate* weakSelf = self;
    library.launch = ^(RxGame* game) {
        [weakSelf showStarting:game];
    };
    self.gearMenu = [[RxGearMenu alloc] init];
    self.gearMenu.open = ^{ [weakSelf openGearMenu]; };
    self.gearMenu.menuShowing = ^BOOL{ return weakSelf.menuWindow != nil && !weakSelf.menuWindow.hidden; };
    self.gearMenu.log = ^(NSString* message) { Report(message); };
    self.window.rootViewController = library;
    [self.window makeKeyAndVisible];
    for (NSNotificationName name in @[UISceneDidActivateNotification, UISceneWillEnterForegroundNotification, UISceneWillConnectNotification])
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(sceneChanged:) name:name object:nil];
    for (NSNotificationName name in @[UIApplicationWillResignActiveNotification, UIApplicationDidBecomeActiveNotification, UIApplicationDidEnterBackgroundNotification, UIApplicationWillEnterForegroundNotification, UIApplicationDidReceiveMemoryWarningNotification, NSProcessInfoThermalStateDidChangeNotification, NSProcessInfoPowerStateDidChangeNotification])
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(appStateChanged:) name:name object:nil];
    [self watchMemoryPressure];
    ReportGeometry(@"launch", @[self.window]);
    return YES;
}

- (void)appStateChanged:(NSNotification*)notification {
    ReportAppState(notification.name);
}

- (void)watchMemoryPressure {
    self.memoryPressure = dispatch_source_create(DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0, DISPATCH_MEMORYPRESSURE_NORMAL | DISPATCH_MEMORYPRESSURE_WARN | DISPATCH_MEMORYPRESSURE_CRITICAL, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
    if (self.memoryPressure == nil) return;
    __weak RxPlayerDelegate* weakSelf = self;
    dispatch_source_set_event_handler(self.memoryPressure, ^{
        dispatch_source_t source = weakSelf.memoryPressure;
        if (source == nil) return;
        const unsigned long level = dispatch_source_get_data(source);
        ReportAppState(level & DISPATCH_MEMORYPRESSURE_CRITICAL ? @"memory pressure critical" : level & DISPATCH_MEMORYPRESSURE_WARN ? @"memory pressure warning" : @"memory pressure normal");
    });
    dispatch_resume(self.memoryPressure);
}

- (NSArray<UIWindow*>*)ownedWindows {
    NSMutableArray<UIWindow*>* windows = [NSMutableArray array];
    if (self.window) [windows addObject:self.window];
    for (UIWindow* window in self.watchedWindows)
        if (window != self.window && [NSStringFromClass([window class]) hasPrefix:@"SDL_"]) [windows addObject:window];
    if (self.menuWindow) [windows addObject:self.menuWindow];
    if (self.diagnostics.window) [windows addObject:self.diagnostics.window];
    if (self.gearMenu.window) [windows addObject:self.gearMenu.window];
    if (self.adjustWindow) [windows addObject:self.adjustWindow];
    if (self.buildNotice.window) [windows addObject:self.buildNotice.window];
    return windows;
}

- (void)sceneChanged:(NSNotification*)notification {
    if (![notification.object isKindOfClass:[UIWindowScene class]]) return;
    BOOL changed = NO;
    for (UIWindow* window in [self ownedWindows]) changed = AttachWindow(window) || changed;
    ReportGeometry(changed ? [notification.name stringByAppendingString:@", windows moved"] : notification.name, [self ownedWindows]);
    [self applyDisplay];
}

- (UIWindow*)gameWindow {
    for (UIWindow* window in self.watchedWindows)
        if (window != self.window && !window.hidden && [NSStringFromClass([window class]) hasPrefix:@"SDL_"]) return window;
    return nil;
}

- (rx::player::DisplayMode)displayMode {
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:DisplayKey(DisplayModeKey, self.game.titleId)];
    return rx::player::ParseDisplayMode(saved.UTF8String ?: "");
}

- (double)displayZoom {
    NSNumber* saved = [NSUserDefaults.standardUserDefaults objectForKey:DisplayKey(DisplayZoomKey, self.game.titleId)];
    return [saved isKindOfClass:[NSNumber class]] ? rx::player::ClampZoom(saved.doubleValue) : rx::player::DefaultZoom;
}

- (rx::player::ViewportOffset)displayOffset {
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    NSNumber* x = [defaults objectForKey:DisplayKey(DisplayOffsetXKey, self.game.titleId)];
    NSNumber* y = [defaults objectForKey:DisplayKey(DisplayOffsetYKey, self.game.titleId)];
    return rx::player::ClampOffset({[x isKindOfClass:[NSNumber class]] ? x.doubleValue : 0.0, [y isKindOfClass:[NSNumber class]] ? y.doubleValue : 0.0});
}

- (void)saveDisplayMode:(rx::player::DisplayMode)mode zoom:(double)zoom {
    [self saveDisplayMode:mode zoom:zoom offset:[self displayOffset]];
}

- (void)saveDisplayMode:(rx::player::DisplayMode)mode zoom:(double)zoom offset:(rx::player::ViewportOffset)offset {
    const auto name = rx::player::DisplayModeName(mode);
    const auto bounded = rx::player::ClampOffset(offset);
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    [defaults setObject:[[NSString alloc] initWithBytes:name.data() length:name.size() encoding:NSUTF8StringEncoding] forKey:DisplayKey(DisplayModeKey, self.game.titleId)];
    [defaults setObject:@(rx::player::ClampZoom(zoom)) forKey:DisplayKey(DisplayZoomKey, self.game.titleId)];
    [defaults setObject:@(bounded.x) forKey:DisplayKey(DisplayOffsetXKey, self.game.titleId)];
    [defaults setObject:@(bounded.y) forKey:DisplayKey(DisplayOffsetYKey, self.game.titleId)];
    [self applyDisplay];
}

- (void)observeDisplayContainer:(UIView*)container metal:(UIView*)metal {
    if (container == self.displayParent && metal == self.displayMetal) return;
    [self.displayParent.layer removeObserver:self forKeyPath:@"bounds"];
    [self.displayMetal.layer removeObserver:self forKeyPath:@"bounds"];
    [self.displayMetal.layer removeObserver:self forKeyPath:@"position"];
    self.displayParent = container;
    self.displayMetal = metal;
    [self.displayBackdrop removeFromSuperview];
    UIView* backdrop = [[UIView alloc] initWithFrame:container.bounds];
    backdrop.backgroundColor = UIColor.blackColor;
    backdrop.userInteractionEnabled = NO;
    backdrop.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [container insertSubview:backdrop belowSubview:metal];
    self.displayBackdrop = backdrop;
    [container.layer addObserver:self forKeyPath:@"bounds" options:0 context:nil];
    [metal.layer addObserver:self forKeyPath:@"bounds" options:0 context:nil];
    [metal.layer addObserver:self forKeyPath:@"position" options:0 context:nil];
}

- (void)applyDisplay {
    UIWindow* window = [self gameWindow];
    if (window == nil) return;
    UIView* metal = MetalView(window);
    UIView* container = metal.superview;
    if (metal == nil || container == nil) {
        if (self.displayAttempts++ < 20) [self performSelector:@selector(applyDisplay) withObject:nil afterDelay:0.5];
        else if (![self.displayReport isEqualToString:@"display: no Metal view"]) {
            self.displayReport = @"display: no Metal view";
            Report(self.displayReport);
        }
        return;
    }
    [self observeDisplayContainer:container metal:metal];
    const CGRect bounds = container.bounds;
    const auto mode = self.adjusting ? self.previewMode : [self displayMode];
    const double zoom = self.adjusting ? self.previewZoom : [self displayZoom];
    const auto offset = self.adjusting ? self.previewOffset : [self displayOffset];
    const auto scale = rx::player::ComputeDisplayScale(mode, zoom, bounds.size.width, bounds.size.height);
    const auto layout = ViewportLayoutFor(mode, zoom, offset, bounds.size);
    const CGRect metalBounds = CGRectMake(0, 0, bounds.size.width, bounds.size.height);
    const CGPoint center = CGPointMake(CGRectGetMidX(bounds) + layout.shift.x, CGRectGetMidY(bounds) + layout.shift.y);
    const CGAffineTransform transform = CGAffineTransformMakeScale(scale.x, scale.y);
    if (!container.clipsToBounds) container.clipsToBounds = YES;
    if (metal.autoresizingMask != UIViewAutoresizingNone) metal.autoresizingMask = UIViewAutoresizingNone;
    if (!CGRectEqualToRect(metal.bounds, metalBounds)) metal.bounds = metalBounds;
    if (!CGPointEqualToPoint(metal.center, center)) metal.center = center;
    if (!CGAffineTransformEqualToTransform(metal.transform, transform)) metal.transform = transform;
    NSString* text = [NSString stringWithFormat:@"display %@: scale %.3f x %.3f offset %.2f %.2f in %@ (%@ in %@)", DisplayTitle(mode, zoom), scale.x, scale.y,
        offset.x, offset.y, NSStringFromCGSize(bounds.size), NSStringFromClass([metal class]), NSStringFromClass([container class])];
    if (![text isEqualToString:self.displayReport]) {
        self.displayReport = text;
        Report(text);
    }
}

- (void)observeValueForKeyPath:(NSString*)keyPath ofObject:(id)object change:(NSDictionary*)change context:(void*)context {
    __weak RxPlayerDelegate* weakSelf = self;
    dispatch_async(dispatch_get_main_queue(), ^{
        [weakSelf applyDisplay];
    });
}

- (void)showDisplayMenu {
    const auto mode = [self displayMode];
    const double zoom = [self displayZoom];
    const CGSize size = (self.displayParent ?: [self gameWindow].rootViewController.view).bounds.size;
    UIAlertController* sheet = [UIAlertController alertControllerWithTitle:@"显示方式"
        message:[NSString stringWithFormat:@"当前：%@。已为 %@ 保存。", DisplayTitle(mode, zoom), [self.game displayTitle]]
        preferredStyle:UIAlertControllerStyleAlert];
    __weak RxPlayerDelegate* weakSelf = self;
    const auto choose = ^(NSString* title, rx::player::DisplayMode chosen) {
        [sheet addAction:[UIAlertAction actionWithTitle:title style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            [weakSelf saveDisplayMode:chosen zoom:zoom];
            [weakSelf closeMenu];
        }]];
    };
    choose(@"适应：完整画面，带黑边", rx::player::DisplayMode::Fit);
    choose(@"填充：无黑边，裁掉边缘", rx::player::DisplayMode::Fill);
    choose(@"拉伸：无黑边，画面拉伸", rx::player::DisplayMode::Stretch);
    for (const int direction : {1, -1}) {
        const double next = rx::player::StepZoom(mode, zoom, size.width, size.height, direction);
        [sheet addAction:[UIAlertAction actionWithTitle:[NSString stringWithFormat:@"%@（%.0f%%）", direction > 0 ? @"放大" : @"缩小", next * 100.0]
            style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
            [weakSelf saveDisplayMode:rx::player::DisplayMode::Zoom zoom:next];
            dispatch_async(dispatch_get_main_queue(), ^{
                [weakSelf showDisplayMenu];
            });
        }]];
    }
    [sheet addAction:[UIAlertAction actionWithTitle:@"调整画面" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
        [weakSelf beginViewportAdjust];
    }]];
    [sheet addAction:[UIAlertAction actionWithTitle:@"完成" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
    }]];
    self.menuWindow.hidden = NO;
    [self.menuWindow.rootViewController presentViewController:sheet animated:YES completion:nil];
}

- (void)beginViewportAdjust {
    if (self.game == nil || self.adjusting) return;
    self.previewMode = [self displayMode];
    self.previewZoom = [self displayZoom];
    self.previewOffset = [self displayOffset];
    self.pinching = NO;
    RxViewportAdjustController* controller = [[RxViewportAdjustController alloc] init];
    __weak RxPlayerDelegate* weakSelf = self;
    controller.dragged = ^(double dx, double dy) { [weakSelf dragPreviewX:dx y:dy]; };
    controller.zoomed = ^(double factor) { [weakSelf scalePreview:factor]; };
    controller.zoomEnded = ^{ [weakSelf snapPreview]; };
    controller.finished = ^{ [weakSelf finishViewportAdjust]; };
    controller.reset = ^{ [weakSelf resetViewportPreview]; };
    self.adjustController = controller;
    UIWindowScene* scene = [self gameWindow].windowScene ?: ActiveWindowScene();
    UIWindow* window = scene ? [[UIWindow alloc] initWithWindowScene:scene] : [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    window.windowLevel = UIWindowLevelNormal + 2;
    window.rootViewController = controller;
    window.tintColor = AccentColor();
    self.adjustWindow = window;
    self.adjusting = YES;
    [self applyDisplay];
    window.hidden = NO;
    Report(@"viewport adjust opened");
}

- (void)dragPreviewX:(double)dx y:(double)dy {
    const auto layout = ViewportLayoutFor(self.previewMode, self.previewZoom, self.previewOffset, self.displayParent.bounds.size);
    self.previewOffset = rx::player::NormalizeOffset({layout.shift.x + dx, layout.shift.y + dy}, layout.slack);
    [self applyDisplay];
}

- (void)scalePreview:(double)factor {
    if (!self.pinching) {
        const CGSize size = self.displayParent.bounds.size;
        const auto scale = rx::player::ComputeDisplayScale(self.previewMode, self.previewZoom, size.width, size.height);
        self.pinchBase = rx::player::ClampZoom(self.previewMode == rx::player::DisplayMode::Zoom ? self.previewZoom : std::max(scale.x, scale.y));
        self.pinching = YES;
    }
    self.previewMode = rx::player::DisplayMode::Zoom;
    self.previewZoom = rx::player::ClampZoom(self.pinchBase * factor);
    [self applyDisplay];
}

- (void)snapPreview {
    self.pinching = NO;
    self.previewZoom = rx::player::SnapZoom(self.previewZoom);
    [self applyDisplay];
}

- (void)resetViewportPreview {
    self.pinching = NO;
    self.previewMode = rx::player::DisplayMode::Fit;
    self.previewZoom = rx::player::DefaultZoom;
    self.previewOffset = {};
    [self applyDisplay];
}

- (void)finishViewportAdjust {
    if (!self.adjusting) return;
    const auto mode = self.previewMode;
    const double zoom = rx::player::SnapZoom(self.previewZoom);
    const auto offset = self.previewOffset;
    self.adjusting = NO;
    self.adjustWindow.hidden = YES;
    self.adjustWindow = nil;
    self.adjustController = nil;
    [self saveDisplayMode:mode zoom:zoom offset:offset];
    Report([NSString stringWithFormat:@"viewport adjust finished: %@, offset %.2f %.2f", DisplayTitle(mode, zoom), offset.x, offset.y]);
}

- (void)showStarting:(RxGame*)game {
    self.game = game;
    UIViewController* controller = [[UIViewController alloc] init];
    controller.view.backgroundColor = UIColor.blackColor;
    self.status = [[UILabel alloc] initWithFrame:CGRectInset(controller.view.bounds, 24, 24)];
    self.status.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.status.numberOfLines = 0;
    self.status.textAlignment = NSTextAlignmentCenter;
    self.status.textColor = SilverColor();
    self.status.font = [UIFont systemFontOfSize:17 weight:UIFontWeightSemibold];
    self.status.text = [NSString stringWithFormat:@"正在启动 %@", [game displayTitle]];
    [controller.view addSubview:self.status];
    self.window.rootViewController = controller;
    [self performSelector:@selector(startGame) withObject:nil afterDelay:0.1];
}

- (void)report:(NSString*)message {
    Report(message);
    self.status.text = message;
}

- (void)watchWindows {
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) continue;
        for (UIWindow* window in ((UIWindowScene*)scene).windows) [self watchWindow:window];
    }
}

- (void)windowBecameVisible:(NSNotification*)notification {
    if (![notification.object isKindOfClass:[UIWindow class]]) return;
    UIWindow* window = notification.object;
    [self watchWindow:window];
    if (window != self.window && [NSStringFromClass([window class]) hasPrefix:@"SDL_"]) {
        const BOOL moved = AttachWindow(window);
        if (!self.window.hidden) {
            Report(@"game window shown; hiding the starting screen");
            self.window.hidden = YES;
        }
        ReportGeometry(moved ? @"game window, moved to the active scene" : @"game window", [self ownedWindows]);
        self.displayAttempts = 0;
        [self applyDisplay];
        [self startGearDot];
    }
}

- (void)watchWindow:(UIWindow*)window {
    if (window == self.menuWindow || window == self.diagnostics.window || window == self.buildNotice.window || window == self.gearMenu.window || window == self.adjustWindow ||
        [self.watchedWindows containsObject:window]) return;
    [self.watchedWindows addObject:window];
    UITapGestureRecognizer* tap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(showMenu:)];
    tap.numberOfTouchesRequired = 3;
    tap.cancelsTouchesInView = NO;
    tap.delaysTouchesBegan = NO;
    tap.delaysTouchesEnded = NO;
    tap.delegate = self;
    [window addGestureRecognizer:tap];
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer*)other {
    return YES;
}

- (void)showMenu:(UITapGestureRecognizer*)tap {
    if (tap.state != UIGestureRecognizerStateEnded || quitting || self.adjusting || (self.menuWindow != nil && !self.menuWindow.hidden)) return;
    UIWindowScene* scene = tap.view.window.windowScene ?: self.window.windowScene;
    self.menuWindow = [self menuWindowInScene:scene];
    self.menuWindow.hidden = NO;
    BOOL showing = self.diagnostics.window != nil && !self.diagnostics.window.hidden;
    UIAlertController* menu = [UIAlertController alertControllerWithTitle:[self.game displayTitle] message:@"RecompileX" preferredStyle:UIAlertControllerStyleAlert];
    menu.popoverPresentationController.delegate = self;
    __weak RxPlayerDelegate* weakSelf = self;
    [menu addAction:[UIAlertAction actionWithTitle:showing ? @"隐藏诊断浮层" : @"显示诊断浮层" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf setDiagnosticsVisible:!showing];
        [weakSelf closeMenu];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:[NSString stringWithFormat:@"显示方式：%@", DisplayTitle([self displayMode], [self displayZoom])]
        style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf showDisplayMenu];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"报告画面问题" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
        [weakSelf reportPicture];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"按键设置" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf showButtonSettings];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:[RxGearMenu enabled] ? @"悬浮圆点：开" : @"悬浮圆点：关" style:UIAlertActionStyleDefault
        handler:^(UIAlertAction*) {
        [weakSelf toggleGearMenu];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"退回游戏库" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [weakSelf confirmQuit];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"继续" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
    }]];
    [self.menuWindow.rootViewController presentViewController:menu animated:YES completion:nil];
}

- (void)closeMenu {
    self.menuWindow.hidden = YES;
}

- (void)reportPicture {
    const auto request = reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "AgcDriverReportPicture_nid_no_patch"));
    const auto pending = reinterpret_cast<bool (*)()>(dlsym(RTLD_DEFAULT, "AgcDriverPictureReportPending_nid_no_patch"));
    if (request == nullptr || pending == nullptr) return;
    request();
    __weak RxPlayerDelegate* weakSelf = self;
    [NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer* timer) {
        if (pending()) return;
        [timer invalidate];
        [weakSelf showNotice:@"画面报告已写入日志" message:@"报告已保存到 player.log，包含当前画面的缩略图和部分游戏着色器。请只分享给你信任的人。"];
    }];
}

- (void)showNotice:(NSString*)title message:(NSString*)message {
    if (self.menuWindow == nil || !self.menuWindow.hidden) return;
    self.menuWindow.hidden = NO;
    UIAlertController* notice = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
    __weak RxPlayerDelegate* weakSelf = self;
    [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
    }]];
    [self.menuWindow.rootViewController presentViewController:notice animated:YES completion:nil];
}

- (void)presentationControllerDidDismiss:(UIPresentationController*)presentationController {
    [self closeMenu];
}

- (UIWindow*)menuWindowInScene:(UIWindowScene*)scene {
    if (self.menuWindow == nil) {
        self.menuWindow = scene ? [[UIWindow alloc] initWithWindowScene:scene] : [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        self.menuWindow.windowLevel = UIWindowLevelAlert;
        self.menuWindow.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
        self.menuWindow.tintColor = AccentColor();
        UIViewController* controller = [[UIViewController alloc] init];
        controller.view.backgroundColor = UIColor.clearColor;
        self.menuWindow.rootViewController = controller;
    }
    return self.menuWindow;
}

- (void)startGearDot {
    if (self.gearMenu == nil || ![RxGearMenu enabled]) return;
    UIWindowScene* scene = self.gearMenu.window.windowScene ?: ActiveWindowScene();
    [self.gearMenu showInScene:scene];
}

- (void)toggleGearMenu {
    const BOOL enabled = ![RxGearMenu enabled];
    [RxGearMenu setEnabled:enabled];
    if (enabled) [self startGearDot];
    else [self.gearMenu hide];
    Report([NSString stringWithFormat:@"gear dot %@", enabled ? @"enabled" : @"disabled"]);
    [self closeMenu];
}

- (void)openGearMenu {
    if (quitting || self.game == nil || self.adjusting || self.gearMenu.window == nil || (self.menuWindow != nil && !self.menuWindow.hidden)) return;
    [self.gearMenu wake];
    self.menuWindow = [self menuWindowInScene:self.gearMenu.window.windowScene ?: self.window.windowScene];
    self.menuWindow.hidden = NO;
    const BOOL showing = self.diagnostics.window != nil && !self.diagnostics.window.hidden;
    __weak RxPlayerDelegate* weakSelf = self;
    UIAlertController* menu = [UIAlertController alertControllerWithTitle:[self.game displayTitle] message:@"RecompileX" preferredStyle:UIAlertControllerStyleAlert];
    [menu addAction:[UIAlertAction actionWithTitle:@"显示方式" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf showDisplayMenu];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:showing ? @"诊断浮层：开" : @"诊断浮层：关" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf setDiagnosticsVisible:!showing];
        [weakSelf closeMenu];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"按键设置" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [weakSelf showButtonSettings];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"退回游戏库" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [weakSelf confirmQuit];
    }]];
    [menu addAction:[UIAlertAction actionWithTitle:@"继续" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
    }]];
    menu.popoverPresentationController.delegate = self;
    Report(@"gear menu opened");
    [self presentInMenu:menu];
}

- (void)presentInMenu:(UIViewController*)controller {
    UIViewController* root = self.menuWindow.rootViewController;
    void (^present)(void) = ^{ [root presentViewController:controller animated:YES completion:nil]; };
    if (root.presentedViewController != nil) [root dismissViewControllerAnimated:NO completion:present];
    else present();
}

- (void)showButtonSettings {
    RxButtonListController* list = [[RxButtonListController alloc] init];
    list.profilePath = InputProfilePath(self.game.titleId);
    list.sharedPath = InputProfilePath(nil);
    list.fileDescription = self.game.titleId.length ? list.profilePath.lastPathComponent
                                                    : [list.profilePath.lastPathComponent stringByAppendingString:@"（所有游戏）"];
    __weak RxPlayerDelegate* weakSelf = self;
    list.done = ^{ [weakSelf closeMenu]; };
    self.menuWindow.hidden = NO;
    UINavigationController* navigation = [[UINavigationController alloc] initWithRootViewController:list];
    navigation.modalPresentationStyle = UIModalPresentationFormSheet;
    navigation.presentationController.delegate = self;
    navigation.modalInPresentation = YES;
    [self presentInMenu:navigation];
}

- (void)confirmQuit {
    UIAlertController* confirm = [UIAlertController alertControllerWithTitle:@"退回游戏库？"
        message:@"上次存档之后的进度会丢失。游戏会停下来，RecompileX 回到游戏库；回到游戏库以后，这次运行里不能再启动游戏。"
        preferredStyle:UIAlertControllerStyleAlert];
    __weak RxPlayerDelegate* weakSelf = self;
    [confirm addAction:[UIAlertAction actionWithTitle:@"退出" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [weakSelf quitToLibrary];
    }]];
    [confirm addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        [weakSelf closeMenu];
    }]];
    [self presentInMenu:confirm];
}

- (void)quitToLibrary {
    if (quitting) return;
    quitting = true;
    [self closeMenu];
    [self.gearMenu hide];
    const auto arm = reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "LibcStartExit_nid_postfix"));
    const auto stop = reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "LibcRequestShutdown_nid_postfix"));
    if (arm == nullptr || stop == nullptr) {
        Report(@"quit: this runtime cannot stop the game in place; ending the process");
        [self endProcess];
        return;
    }
    parkWatch = rx::player::ParkWatch();
    arm();
    stop();
    Report(@"quit: the game is asked to stop; watching the processor load");
    [self samplePark];
}

- (void)samplePark {
    const double cpu = [self.diagnostics cpuPercent];
    Report([NSString stringWithFormat:@"quit: processor load %.1f%% (sample %d)", cpu, parkWatch.Samples() + 1]);
    switch (parkWatch.Observe(cpu)) {
    case rx::player::ParkVerdict::Waiting:
        [self performSelector:@selector(samplePark) withObject:nil afterDelay:0.25];
        return;
    case rx::player::ParkVerdict::StillRunning:
        Report([NSString stringWithFormat:@"quit: the game is still running after %d samples; ending the process", parkWatch.Samples()]);
        [self endProcess];
        return;
    case rx::player::ParkVerdict::Unverified:
        Report(@"quit: the game's stop is not confirmed; returning to the library anyway");
        break;
    case rx::player::ParkVerdict::Parked:
        Report(@"quit: the game stopped");
        break;
    }
    [self returnToLibrary];
}

- (void)returnToLibrary {
    SyncWrittenPathsInBackground();
    [[NSNotificationCenter defaultCenter] removeObserver:self name:UIWindowDidBecomeVisibleNotification object:nil];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:UIWindowDidBecomeKeyNotification object:nil];
    [self.displayParent.layer removeObserver:self forKeyPath:@"bounds"];
    [self.displayMetal.layer removeObserver:self forKeyPath:@"bounds"];
    [self.displayMetal.layer removeObserver:self forKeyPath:@"position"];
    [self.displayBackdrop removeFromSuperview];
    self.displayParent = nil;
    self.displayMetal = nil;
    self.displayBackdrop = nil;
    for (UIWindow* window in self.watchedWindows)
        for (UIGestureRecognizer* gesture in window.gestureRecognizers.copy)
            if (gesture.delegate == self) [window removeGestureRecognizer:gesture];
    self.window.rootViewController = [self stoppedLibrary];
    self.window.hidden = NO;
    [self.window makeKeyWindow];
    for (UIWindow* window in self.watchedWindows)
        if ([NSStringFromClass([window class]) hasPrefix:@"SDL_"]) window.hidden = YES;
    [self.watchedWindows removeAllObjects];
    self.game = nil;
    Report(@"quit: back in the library");
}

- (RxLibraryController*)stoppedLibrary {
    RxLibraryController* library = [[RxLibraryController alloc] init];
    __weak RxPlayerDelegate* weakSelf = self;
    library.launch = ^(RxGame*) {
        RxPlayerDelegate* delegate = weakSelf;
        UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"游戏已停止"
            message:@"回到游戏库以后，这次运行里不能再启动游戏。要再玩，请关闭 RecompileX 再重新打开。"
            preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"留在游戏库" style:UIAlertActionStyleCancel handler:nil]];
        [alert addAction:[UIAlertAction actionWithTitle:@"关闭 RecompileX" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
            [delegate endProcess];
        }]];
        [delegate.window.rootViewController presentViewController:alert animated:YES completion:nil];
    };
    return library;
}

- (void)endProcess {
    Report(@"quit: ending the process with _exit(0)");
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        SyncWrittenPathsNow();
        std::fflush(nullptr);
        _exit(0);
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(8.0 * NSEC_PER_SEC)), dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0), ^{
        Report(@"quit: the written paths sync did not finish within 8 seconds; ending the process with _exit(0)");
        _exit(0);
    });
}

- (void)prepareInputMapping {
    NSString* path = InputProfilePath(nil);
    NSFileManager* files = [NSFileManager defaultManager];
    if ([files fileExistsAtPath:path] || [files createFileAtPath:path contents:[NSData data] attributes:nil])
        setenv("ANYPS5_INPUT_CONFIG", path.fileSystemRepresentation, 1);
    else
        Report([NSString stringWithFormat:@"input mapping: cannot create %@; the game will look in its own folder", path]);
    setenv("ANYPS5_INPUT_WATCH", "1", 1);
}

- (void)setDiagnosticsVisible:(BOOL)visible {
    [RxDiagnostics setEnabled:visible];
    if (visible) [self.diagnostics showInScene:self.window.windowScene];
    else [self.diagnostics hide];
}

- (void)keepShaderCache {
    NSFileManager* files = NSFileManager.defaultManager;
    NSString* caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    if (caches == nil) return;
    [files createDirectoryAtPath:caches withIntermediateDirectories:YES attributes:nil error:nil];
    NSString* kept = [caches stringByAppendingPathComponent:@"shader_cache"];
    NSString* bundled = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"shader_cache"];
    if (![files fileExistsAtPath:kept] && [files fileExistsAtPath:bundled]) [files moveItemAtPath:bundled toPath:kept error:nil];
    setenv("ANYPS5_SHADER_CACHE_DIR", kept.fileSystemRepresentation, 0);
}

- (void)limitShaderMemory {
    setenv("APS5_RESOURCE_PLAN_MB", "192", 0);
    setenv("APS5_RESULT_MEMO_MB", "96", 0);
    setenv("APS5_NO_RESULT_MEMO_GROWTH", "1", 0);
}

- (void)forwardIndirectRecordWords {
    setenv("APS5_DRAW_CACHE_PUSH_WORD", "1", 0);
}

- (void)skipReplacedCopies {
    setenv("APS5_PROVEN_OVERWRITE", "1", 0);
}

- (void)importOnlyUsedMemory {
    setenv("APS5_UNUSED_MEMORY_FROM_MIB", "768", 0);
}

- (void)keepGameMemoryInFile {
    setenv("APS5_DIRECT_MEMORY_FOLDER", NSTemporaryDirectory().fileSystemRepresentation, 0);
    setenv("APS5_DIRECT_MEMORY_FILE_FROM_MIB", "768", 0);
}

- (void)startGame {
    RxGame* game = self.game;
    NSString* documents = DocumentsPath();
    RedirectOutput([documents stringByAppendingPathComponent:@"player.log"]);
    Report([NSString stringWithFormat:@"starting %@ (%@) from %@", [game displayTitle], game.titleId ?: @"Game.dylib", game.library.lastPathComponent]);
    NSString* failure = nil;
    NSString* root = [RxLibrary prepareRootForGame:game error:&failure];
    if (root == nil) {
        [self report:failure];
        return;
    }
    NSString* vulkan = [NSBundle.mainBundle.privateFrameworksPath stringByAppendingPathComponent:@"libMoltenVK.dylib"];
    // Global switches are defaults. Explicit per-file settings still win.
    [RxDrawThreads apply];
    [RxGraphicsPasses apply];
    [RxShaderMath apply];
    RXLApplyLauncherEnvironment(game.titleId, root);
    const char* shaderMath = std::getenv("APS5_HOST_SHADER_MATH");
    const bool hostMath = shaderMath != nullptr && *shaderMath != '\0' && std::strcmp(shaderMath, "0") != 0;
    Report(hostMath ? @"shaders use the phone's own rules for numbers" : @"shaders imitate the console's rules for numbers");
    std::fprintf(stderr, "player: draw pipeline requested=%d enabled=%d; faster passes requested=%d list forced=%d\n",
        [RxDrawThreads enabled], std::getenv("APS5_DRAW_PIPELINE") != nullptr,
        [RxGraphicsPasses enabled], std::getenv("RX_LIST_GPU_BUFFERS") != nullptr);
    setenv("ANYPS5_VULKAN_LIBRARY", vulkan.fileSystemRepresentation, 1);
    setenv("SDL_VULKAN_LIBRARY", vulkan.fileSystemRepresentation, 1);
    [self prepareInputMapping];
    [self keepShaderCache];
    [self limitShaderMemory];
    [self skipReplacedCopies];
    [self forwardIndirectRecordWords];
    [self importOnlyUsedMemory];
    [self keepGameMemoryInFile];
    if (NSString* roots = [NSBundle.mainBundle pathForResource:@"TrustedRoots" ofType:@"pem"]; roots != nil) setenv("SSL_CERT_FILE", roots.fileSystemRepresentation, 0);
    if (chdir(root.fileSystemRepresentation) != 0) {
        [self report:@"无法打开游戏文件夹。"];
        return;
    }
    Report([NSString stringWithFormat:@"game root %@", root]);
    void* handle = dlopen(game.library.fileSystemRepresentation, RTLD_NOW | RTLD_GLOBAL);
    if (handle == nullptr) {
        NSString* reason = [NSString stringWithUTF8String:dlerror() ?: "未知错误"];
        if (game.file)
            reason = [reason stringByAppendingString:@"\n\n这个游戏是以文件方式添加的，尚未签名。请在 LiveContainer 的 Tweaks 标签页点右上角的签名按钮，不要打开该游戏的开关，然后关闭 RecompileX，再从 LiveContainer 的 app 列表重新打开。"];
        else
            reason = [reason stringByAppendingString:@"\n\n如果原因里提到签名（code signature），请在 LiveContainer 里打开 RecompileX 的设置，点「强制重新签名」，然后重新打开 RecompileX。"];
        [self report:[NSString stringWithFormat:@"无法加载游戏程序库：%@", reason]];
        return;
    }
    const auto* base = static_cast<const std::uint64_t*>(dlsym(handle, "rx_module_base"));
    const auto* entry = static_cast<const std::uint64_t*>(dlsym(handle, "rx_guest_entry"));
    const auto start = reinterpret_cast<StartGuest>(dlsym(RTLD_DEFAULT, "Aps5StartGuest_nid_no_patch"));
    enterGuestMainStack = reinterpret_cast<EnterGuestMainStack>(dlsym(RTLD_DEFAULT, "EnterGuestMainStack_nid_no_patch"));
    if (base == nullptr || entry == nullptr || start == nullptr || enterGuestMainStack == nullptr) {
        [self report:@"游戏程序库或系统库缺少启动函数。"];
        return;
    }
    guestEntry = reinterpret_cast<GuestEntry>(*base + *entry);
    BuildGuestArguments();
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(windowBecameVisible:) name:UIWindowDidBecomeVisibleNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(windowBecameVisible:) name:UIWindowDidBecomeKeyNotification object:nil];
    [self watchWindows];
    if ([RxDiagnostics enabled]) [self.diagnostics showInScene:self.window.windowScene];
    [self.buildNotice watchInScene:self.window.windowScene];
    [self.displayRate holdOnScreen:self.window.windowScene.screen ?: UIScreen.mainScreen];
    self.threadReports = StartThreadReports();
    std::fprintf(stderr, "player: starting the game at %#llx\n", static_cast<unsigned long long>(*base + *entry));
    start(RunGuest, guestArguments.data());
}

@end

int main(int argc, char** argv) {
    processArgumentCount = argc;
    processArguments = argv;
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([RxPlayerDelegate class]));
    }
}
