#import <UIKit/UIKit.h>

@interface RxGearMenu : NSObject
@property(nonatomic, readonly) UIWindow* window;
@property(nonatomic, copy) void (^open)(void);
@property(nonatomic, copy) BOOL (^menuShowing)(void);
@property(nonatomic, copy) void (^log)(NSString* message);
+ (BOOL)enabled;
+ (void)setEnabled:(BOOL)enabled;
- (void)showInScene:(UIWindowScene*)scene;
- (void)hide;
- (void)wake;
- (CGRect)anchorRectInView:(UIView*)view;
@end
