#import <UIKit/UIKit.h>

@interface RXLauncherSettingsViewController : UITableViewController
@property(nonatomic, copy) void (^launch)(void);
- (instancetype)initWithTitleId:(NSString*)titleId name:(NSString*)name root:(NSString*)root;
@end

void RXLApplyLauncherEnvironment(NSString* titleId, NSString* root);
NSString* RXLShaderCacheDefaultPath(NSString* titleId);
