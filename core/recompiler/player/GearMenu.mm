#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#import "GearMenu.h"

#include "GearLayout.hpp"

namespace {

NSString* const EnabledKey = @"RXGearMenuEnabled";
NSString* const PositionKey = @"RXGearMenuPosition";
const CGFloat DotRadius = 22;
const CGFloat FadedAlpha = 0.35;
const NSTimeInterval FadeDelay = 5;
const NSTimeInterval FadeDuration = 0.4;
const NSTimeInterval WakeDuration = 0.2;

rx::player::gear::Rect FeasibleRectOf(UIView* view) {
    const UIEdgeInsets insets = view.safeAreaInsets;
    const CGRect bounds = view.bounds;
    return rx::player::gear::FeasibleRect({bounds.origin.x, bounds.origin.y, bounds.size.width, bounds.size.height}, insets.top, insets.left,
        insets.bottom, insets.right, DotRadius);
}

rx::player::gear::Point SavedFraction() {
    NSArray* saved = [NSUserDefaults.standardUserDefaults arrayForKey:PositionKey];
    if (saved.count != 2) return rx::player::gear::TopCentre;
    return {[(NSNumber*)saved[0] doubleValue], [(NSNumber*)saved[1] doubleValue]};
}

}

@interface RxGearMenuWindow : UIWindow
@property(nonatomic, strong) UIView* dot;
@end

@implementation RxGearMenuWindow

- (UIView*)hitTest:(CGPoint)point withEvent:(UIEvent*)event {
    if (self.dot == nil) return nil;
    const CGRect bounds = self.dot.bounds;
    const CGPoint local = [self.dot convertPoint:point fromView:self];
    const rx::player::gear::Point centre{CGRectGetMidX(bounds), CGRectGetMidY(bounds)};
    if (!rx::player::gear::InsideCircle({local.x, local.y}, centre, CGRectGetWidth(bounds) * 0.5)) return nil;
    return self.dot;
}

@end

@interface RxGearMenu ()
- (void)scheduleFade;
@end

@interface RxGearRootController : UIViewController
@property(nonatomic, weak) RxGearMenu* gear;
@property(nonatomic, strong) UIView* dot;
@property(nonatomic, assign) CGPoint dragOrigin;
@end

@implementation RxGearRootController

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.clearColor;
    self.dot = [[UIView alloc] initWithFrame:CGRectMake(0, 0, DotRadius * 2, DotRadius * 2)];
    self.dot.backgroundColor = [UIColor colorWithRed:0.06 green:0.07 blue:0.08 alpha:0.85];
    self.dot.layer.cornerRadius = DotRadius;
    self.dot.layer.borderWidth = 2.5;
    self.dot.layer.borderColor = UIColor.whiteColor.CGColor;
    self.dot.layer.masksToBounds = YES;
    [self.view addSubview:self.dot];
    UIView* core = [[UIView alloc] initWithFrame:CGRectMake(DotRadius - 5, DotRadius - 5, 10, 10)];
    core.backgroundColor = UIColor.whiteColor;
    core.layer.cornerRadius = 5;
    [self.dot addSubview:core];
    UIPanGestureRecognizer* pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(dotDragged:)];
    pan.maximumNumberOfTouches = 1;
    [self.dot addGestureRecognizer:pan];
    UITapGestureRecognizer* tap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(dotTapped:)];
    [tap requireGestureRecognizerToFail:pan];
    [self.dot addGestureRecognizer:tap];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    [self placeDot];
}

- (void)viewSafeAreaInsetsDidChange {
    [super viewSafeAreaInsetsDidChange];
    [self placeDot];
}

- (void)placeDot {
    const rx::player::gear::Point centre = rx::player::gear::CentreOf(FeasibleRectOf(self.view), SavedFraction());
    self.dot.center = CGPointMake(centre.x, centre.y);
}

- (void)dotDragged:(UIPanGestureRecognizer*)pan {
    const CGPoint translation = [pan translationInView:self.view];
    const rx::player::gear::Rect feasible = FeasibleRectOf(self.view);
    if (pan.state == UIGestureRecognizerStateBegan) {
        [self.gear wake];
        self.dragOrigin = CGPointMake(self.dot.center.x - translation.x, self.dot.center.y - translation.y);
    }
    if (pan.state == UIGestureRecognizerStateBegan || pan.state == UIGestureRecognizerStateChanged) {
        const rx::player::gear::Point moved =
            rx::player::gear::ClampedCentre(feasible, {self.dragOrigin.x + translation.x, self.dragOrigin.y + translation.y});
        self.dot.center = CGPointMake(moved.x, moved.y);
    } else if (pan.state == UIGestureRecognizerStateEnded) {
        const rx::player::gear::Point fraction = rx::player::gear::FractionOf(feasible, {self.dot.center.x, self.dot.center.y});
        [NSUserDefaults.standardUserDefaults setObject:@[@(fraction.x), @(fraction.y)] forKey:PositionKey];
        if (self.gear.log) self.gear.log([NSString stringWithFormat:@"gear dot moved to %.3f, %.3f of the safe area", fraction.x, fraction.y]);
        [self.gear scheduleFade];
    } else if (pan.state == UIGestureRecognizerStateCancelled || pan.state == UIGestureRecognizerStateFailed) {
        [self placeDot];
        [self.gear scheduleFade];
    }
}

- (void)dotTapped:(UITapGestureRecognizer*)tap {
    if (tap.state != UIGestureRecognizerStateEnded || self.gear == nil) return;
    [self.gear wake];
    if (self.gear.open) self.gear.open();
}

@end

@interface RxGearMenu ()
@property(nonatomic, strong) UIWindow* window;
@property(nonatomic, strong) UIView* dot;
@property(nonatomic, strong) NSTimer* fadeTimer;
@end

@implementation RxGearMenu

+ (BOOL)enabled {
    NSNumber* saved = [NSUserDefaults.standardUserDefaults objectForKey:EnabledKey];
    return saved == nil ? YES : saved.boolValue;
}

+ (void)setEnabled:(BOOL)enabled {
    [NSUserDefaults.standardUserDefaults setBool:enabled forKey:EnabledKey];
}

- (void)showInScene:(UIWindowScene*)scene {
    if (self.window == nil) {
        self.window = scene ? [[RxGearMenuWindow alloc] initWithWindowScene:scene] : [[RxGearMenuWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
        self.window.windowLevel = UIWindowLevelNormal + 1;
        self.window.backgroundColor = UIColor.clearColor;
        RxGearRootController* controller = [[RxGearRootController alloc] init];
        controller.gear = self;
        controller.view.backgroundColor = UIColor.clearColor;
        self.window.rootViewController = controller;
        self.dot = controller.dot;
        ((RxGearMenuWindow*)self.window).dot = self.dot;
        if (self.log) self.log(@"gear dot window created");
    }
    if (scene != nil && self.window.windowScene != scene) self.window.windowScene = scene;
    const CGRect bounds = scene ? scene.coordinateSpace.bounds : UIScreen.mainScreen.bounds;
    if (!CGRectEqualToRect(self.window.frame, bounds)) self.window.frame = bounds;
    const BOOL wasHidden = self.window.hidden;
    self.window.hidden = NO;
    [self wake];
    if (wasHidden && self.log) self.log(@"gear dot shown");
}

- (void)hide {
    [self cancelFade];
    self.window.hidden = YES;
}

- (void)wake {
    if (self.window == nil) return;
    [UIView animateWithDuration:WakeDuration animations:^{
        self.dot.alpha = 1;
    }];
    [self scheduleFade];
}

- (CGRect)anchorRectInView:(UIView*)view {
    const CGRect bounds = self.dot.bounds;
    const CGPoint centre = [view convertPoint:CGPointMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds)) fromView:self.dot];
    return CGRectMake(centre.x, centre.y, 1, 1);
}

- (void)scheduleFade {
    [self cancelFade];
    self.fadeTimer = [NSTimer timerWithTimeInterval:FadeDelay target:self selector:@selector(fadeDot) userInfo:nil repeats:NO];
    [[NSRunLoop mainRunLoop] addTimer:self.fadeTimer forMode:NSRunLoopCommonModes];
}

- (void)cancelFade {
    [self.fadeTimer invalidate];
    self.fadeTimer = nil;
}

- (void)fadeDot {
    self.fadeTimer = nil;
    if (self.menuShowing && self.menuShowing()) {
        [self scheduleFade];
        return;
    }
    if (self.window.hidden) return;
    [UIView animateWithDuration:FadeDuration animations:^{
        self.dot.alpha = FadedAlpha;
    }];
}

- (void)dealloc {
    [self.fadeTimer invalidate];
}

@end
