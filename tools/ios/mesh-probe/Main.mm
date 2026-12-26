#import <UIKit/UIKit.h>
#include <functional>
#include <string>

bool runProbe(const std::string&, const std::function<void(const std::string&)>&);

@interface ProbeApp : UIResponder <UIApplicationDelegate>
@property(nonatomic,strong) UIWindow* window;
@property(nonatomic,strong) UITextView* output;
@property(nonatomic,strong) NSURL* file;
@property(nonatomic,strong) UIButton* share;
@end

@implementation ProbeApp
- (void)shareResult:(UIButton*)button {
    UIActivityViewController* sheet = [[UIActivityViewController alloc] initWithActivityItems:@[self.file] applicationActivities:nil];
    sheet.popoverPresentationController.sourceView = button;
    sheet.popoverPresentationController.sourceRect = button.bounds;
    [self.window.rootViewController presentViewController:sheet animated:YES completion:nil];
}
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    UIViewController* vc = [UIViewController new];
    self.window.rootViewController = vc;
    vc.view.backgroundColor = UIColor.systemBackgroundColor;
    self.output = [UITextView new];
    self.output.editable = NO;
    self.output.font = [UIFont monospacedSystemFontOfSize:13 weight:UIFontWeightRegular];
    self.share = [UIButton buttonWithType:UIButtonTypeSystem];
    [self.share setTitle:@"分享 r28 测试报告" forState:UIControlStateNormal];
    [self.share addTarget:self action:@selector(shareResult:) forControlEvents:UIControlEventTouchUpInside];
    UIStackView* stack = [[UIStackView alloc] initWithArrangedSubviews:@[self.share,self.output]];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [vc.view addSubview:stack];
    UILayoutGuide* area = vc.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[[stack.topAnchor constraintEqualToAnchor:area.topAnchor],
        [stack.bottomAnchor constraintEqualToAnchor:area.bottomAnchor], [stack.leadingAnchor constraintEqualToAnchor:area.leadingAnchor],
        [stack.trailingAnchor constraintEqualToAnchor:area.trailingAnchor], [self.share.heightAnchor constraintEqualToConstant:54]]];
    [self.window makeKeyAndVisible];
    NSURL* docs = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    self.file = [docs URLByAppendingPathComponent:[NSString stringWithFormat:@"r28-%.0f.txt", NSDate.date.timeIntervalSince1970]];
    NSString* root = NSBundle.mainBundle.resourcePath;
    NSString* sha = [NSString stringWithContentsOfFile:[root stringByAppendingPathComponent:@"library.sha256"] encoding:NSUTF8StringEncoding error:nil];
    NSString* header = [NSString stringWithFormat:@"r28 iOS %@ pre-sign SHA256 %@",UIDevice.currentDevice.systemVersion,sha];
    self.output.text = header;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^{
        NSMutableString* text = [header mutableCopy];
        auto emit = [self,text](const std::string& line) {
            @autoreleasepool {
                [text appendFormat:@"%s\n",line.c_str()];
                NSError* err = nil;
                [text writeToURL:self.file atomically:YES encoding:NSUTF8StringEncoding error:&err];
                NSString* snapshot = err ? [NSString stringWithFormat:@"WRITE FAILED %@\n%@",err,text] : [text copy];
                dispatch_async(dispatch_get_main_queue(), ^{
                    self.output.text = snapshot;
                    [self.output scrollRangeToVisible:NSMakeRange(snapshot.length,0)];
                });
            }
        };
        emit("START");
        bool passed = runProbe(root.fileSystemRepresentation,emit);
        emit(passed ? "RESULT PASS 15/15" : "RESULT FAIL");
    });
    return YES;
}
@end
int main(int argc,char** argv) {
    @autoreleasepool { return UIApplicationMain(argc,argv,nil,NSStringFromClass(ProbeApp.class)); }
}
