#import <UIKit/UIKit.h>
#include "prx/libSceAgcDriver/Execution/include/PipelineFailure.hpp"

@protocol RxFailureMenu
- (void)hide;
@end

@protocol RxFailureHost
- (void)closeMenu;
- (void)returnToLibrary;
- (id<RxFailureMenu>)gearMenu;
- (UIWindow*)window;
- (id)game;
@end

namespace AgcDriver::PipelineFailure {

std::filesystem::path Documents() {
    @autoreleasepool {
        NSURL* directory = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
        const char* path = directory.fileSystemRepresentation;
        return path ? std::filesystem::path(path) : std::filesystem::path{};
    }
}

void ReturnToHost() noexcept {
    static std::atomic<bool> returning{false};
    if (returning.exchange(true)) return;
    if (!LibcExitStarted_nid_no_patch()) LibcStartExit_nid_postfix();
    LibcRequestShutdown_nid_postfix();
    dispatch_async(dispatch_get_main_queue(), ^{
        @try {
            id delegate = UIApplication.sharedApplication.delegate;
            if (![delegate isKindOfClass:NSClassFromString(@"RxPlayerDelegate")] || ![delegate respondsToSelector:@selector(returnToLibrary)] ||
                ![delegate respondsToSelector:@selector(game)] || ![delegate respondsToSelector:@selector(window)]) {
                std::fprintf(stderr, "[pipeline] host unavailable; playback stopped\n");
                return;
            }
            id<RxFailureHost> host = delegate;
            if (![host game]) return;
            if ([delegate respondsToSelector:@selector(closeMenu)]) [host closeMenu];
            if ([delegate respondsToSelector:@selector(gearMenu)]) [[host gearMenu] hide];
            [host returnToLibrary];
            UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"着色器编译失败，游戏已停止"
                message:@"请保留 player.log 和 Documents/PipelineEvidence-r32 中的诊断文件（如有）。重新运行前请关闭并重新打开播放器。" preferredStyle:UIAlertControllerStyleAlert];
            [alert addAction:[UIAlertAction actionWithTitle:@"返回游戏库" style:UIAlertActionStyleDefault handler:nil]];
            [[host window].rootViewController presentViewController:alert animated:YES completion:nil];
            std::fprintf(stderr, "[pipeline] host returned to stopped library\n");
        } @catch (NSException* exception) {
            std::fprintf(stderr, "[pipeline] host transition failed: %s\n", exception.name.UTF8String);
        }
    });
}

}
