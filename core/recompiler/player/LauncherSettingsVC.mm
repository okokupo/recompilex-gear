#import "LauncherSettingsVC.h"

#include "LauncherEnv.hpp"
#include "SystemLanguage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using rx::launcher::EnvEntry;
using rx::launcher::SettingId;
using rx::launcher::kSettingCount;

constexpr std::string_view kGame = "game";
constexpr SettingId kEnvHelp = static_cast<SettingId>(kSettingCount);
constexpr SettingId kProblems = static_cast<SettingId>(kSettingCount + 1);
constexpr SettingId kReset = static_cast<SettingId>(kSettingCount + 2);

NSString* Text(std::string_view text) {
    return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
}

std::string Bytes(NSString* text) {
    return std::string(text.UTF8String ?: "");
}

std::string ReadText(NSString* path) {
    NSData* data = [NSData dataWithContentsOfFile:path];
    if (data == nil || data.length > 1024 * 1024) return {};
    return std::string(static_cast<const char*>(data.bytes), data.length);
}

NSString* DocumentsPath() {
    return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
}

NSString* GameName(NSString* titleId) {
    return titleId.length ? titleId : @"Game";
}

NSString* RootPath(NSString* root, NSString* titleId) {
    if (root.length) return root;
    return [[DocumentsPath() stringByAppendingPathComponent:@"RecompileX"] stringByAppendingPathComponent:GameName(titleId)];
}

struct Loaded {
    std::string globalText;
    std::string gameText;
    bool sameFile = false;
};

Loaded LoadEnvFiles(NSString* root, NSString* titleId) {
    Loaded files;
    NSString* global = [DocumentsPath() stringByAppendingPathComponent:@"env.txt"];
    NSString* game = [RootPath(root, titleId) stringByAppendingPathComponent:@"env.txt"];
    files.sameFile = [game isEqualToString:global];
    files.globalText = ReadText(global);
    files.gameText = files.sameFile ? files.globalText : ReadText(game);
    return files;
}

rx::launcher::env::Plan Compose(const Loaded& files, std::string_view stored, std::string_view fallback) {
    return rx::launcher::env::Compose({stored, files.globalText, files.gameText, files.sameFile, fallback});
}

NSArray<NSString*>* ChoiceTitles(SettingId setting, bool* custom) {
    const rx::launcher::KeyInfo& info = rx::launcher::Info(setting);
    *custom = false;
    NSMutableArray<NSString*>* titles = [NSMutableArray array];
    switch (setting) {
        case SettingId::Language:
            for (const rx::launcher::Choice& choice : info.choices)
                if (choice.value == "auto" || choice.value == "0" || choice.value == "1" || choice.value == "10" || choice.value == "11" || choice.value == "21" || choice.value == "30") [titles addObject:Text(choice.label)];
            [titles addObject:@"其他（输入编号）"];
            *custom = true;
            break;
        case SettingId::Rumble:
        case SettingId::FpsLimit:
            for (const rx::launcher::Choice& preset : info.presets) [titles addObject:Text(preset.label)];
            [titles addObject:@"自定义"];
            *custom = true;
            break;
        case SettingId::PresentMode:
            for (const rx::launcher::Choice& choice : info.choices)
                [titles addObject:choice.value == "fifo" ? Text(choice.label) : [Text(choice.label) stringByAppendingString:@"（实验）"]];
            break;
        default:
            for (const rx::launcher::Choice& choice : info.choices) [titles addObject:Text(choice.label)];
            break;
    }
    return titles;
}

NSString* ValueText(SettingId setting, const std::string& value) {
    const rx::launcher::KeyInfo& info = rx::launcher::Info(setting);
    switch (setting) {
        case SettingId::Language:
        case SettingId::Upscale:
        case SettingId::Aspect:
            for (const rx::launcher::Choice& choice : info.choices)
                if (choice.value == value) return Text(choice.label);
            return Text(value);
        case SettingId::PresentMode: {
            bool custom = false;
            NSArray<NSString*>* titles = ChoiceTitles(setting, &custom);
            const auto index = static_cast<NSUInteger>(std::find_if(info.choices.begin(), info.choices.end(), [&](const rx::launcher::Choice& choice) { return choice.value == value; }) - info.choices.begin());
            return index < titles.count ? titles[index] : Text(value);
        }
        case SettingId::Rumble:
            for (const rx::launcher::Choice& preset : info.presets)
                if (preset.value == value) return Text(preset.label);
            return [NSString stringWithFormat:@"%@%%", Text(value)];
        case SettingId::FpsLimit:
            for (const rx::launcher::Choice& preset : info.presets)
                if (preset.value == value) return Text(preset.label);
            return [NSString stringWithFormat:@"每秒 %@ 帧", Text(value)];
        case SettingId::ShaderCacheDir:
            return value.empty() ? @"未设置" : Text(value);
        default:
            return Text(value);
    }
}

}

NSString* RXLShaderCacheDefaultPath(NSString* titleId) {
    return [[[DocumentsPath() stringByAppendingPathComponent:@"RecompileX"] stringByAppendingPathComponent:@"ShaderCache"]
        stringByAppendingPathComponent:GameName(titleId)];
}

void RXLApplyLauncherEnvironment(NSString* titleId, NSString* root) {
    const Loaded files = LoadEnvFiles(root, titleId);
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:[NSString stringWithFormat:@"RXLauncherSettings.%@", GameName(titleId)]];
    const std::string fallback = Bytes(RXLShaderCacheDefaultPath(titleId));
    rx::launcher::env::Plan plan = Compose(files, Bytes(saved), fallback);
    const std::string_view cacheName = rx::launcher::Info(SettingId::ShaderCacheDir).env;
    const auto it = std::find_if(plan.set.begin(), plan.set.end(), [&](const EnvEntry& entry) { return entry.name == cacheName; });
    if (it != plan.set.end() && it->value == fallback) {
        NSError* failure = nil;
        if (![NSFileManager.defaultManager createDirectoryAtPath:Text(fallback) withIntermediateDirectories:YES attributes:nil error:&failure]) {
            std::fprintf(stderr, "player: launcher shader cache folder not created: %s\n", failure.localizedDescription.UTF8String ?: "");
            plan.set.erase(it);
            plan.unset.emplace_back(cacheName);
        }
    }
    std::vector<std::string> preferred;
    for (NSString* identifier in NSLocale.preferredLanguages) preferred.emplace_back(identifier.UTF8String ?: "");
    const std::string_view languageName = rx::launcher::Info(SettingId::Language).env;
    const auto language = std::find_if(plan.set.begin(), plan.set.end(), [&](const EnvEntry& entry) { return entry.name == languageName; });
    if (language != plan.set.end() && rx::launcher::syslang::IsAuto(language->value)) {
        const rx::launcher::syslang::Resolution resolution = rx::launcher::syslang::Resolve(preferred, {});
        std::fprintf(stderr, "player: game language: %s -> %d%s\n", resolution.tag.empty() ? "no preferred language recognised" : resolution.tag.c_str(), resolution.language,
            resolution.alternative ? " (same-family alternative)" : resolution.recognised ? "" : " (default)");
        language->value = std::to_string(resolution.language);
    }
    for (const EnvEntry& entry : plan.set) setenv(entry.name.c_str(), entry.value.c_str(), 1);
    for (const std::string& name : plan.unset) unsetenv(name.c_str());
    if (!plan.global.invalid.empty() || !plan.game.invalid.empty())
        std::fprintf(stderr, "player: launcher %s\n", (rx::launcher::envfile::FormatReport(plan.global) + (files.sameFile ? std::string() : rx::launcher::envfile::FormatReport(plan.game))).c_str());
    std::fprintf(stderr, "player: launcher environment: %zu set, %zu unset, %zu line(s) refused\n", plan.set.size(), plan.unset.size(),
        rx::launcher::env::InvalidLineCount(plan));
}

@interface RXLauncherListController : UITableViewController
@property(nonatomic, copy) NSString* rowTitle;
@property(nonatomic, copy) NSArray<NSString*>* titles;
@property(nonatomic, copy) NSArray<NSString*>* details;
@property(nonatomic, assign) NSInteger current;
@property(nonatomic, copy) void (^pick)(NSInteger index);
@end

@implementation RXLauncherListController

- (instancetype)init {
    return [super initWithStyle:UITableViewStyleInsetGrouped];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    self.tableView.backgroundColor = UIColor.blackColor;
    self.title = self.rowTitle;
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"item"];
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return static_cast<NSInteger>(self.titles.count);
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"item" forIndexPath:indexPath];
    const auto index = static_cast<NSUInteger>(indexPath.row);
    cell.accessoryType = UITableViewCellAccessoryNone;
    cell.selectionStyle = self.pick ? UITableViewCellSelectionStyleDefault : UITableViewCellSelectionStyleNone;
    if (index < self.details.count) {
        UIListContentConfiguration* content = [UIListContentConfiguration subtitleCellConfiguration];
        content.text = self.titles[index];
        content.secondaryText = self.details[index];
        content.textProperties.color = UIColor.whiteColor;
        content.secondaryTextProperties.color = UIColor.systemGrayColor;
        content.textProperties.numberOfLines = 0;
        content.secondaryTextProperties.numberOfLines = 0;
        cell.contentConfiguration = content;
        return cell;
    }
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    content.text = self.titles[index];
    cell.contentConfiguration = content;
    if (indexPath.row == self.current) cell.accessoryType = UITableViewCellAccessoryCheckmark;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    if (self.pick == nil) return;
    void (^pick)(NSInteger) = self.pick;
    [self.navigationController popViewControllerAnimated:YES];
    pick(indexPath.row);
}
@end

@interface RXLauncherSettingsViewController () {
    NSString* _key;
    NSString* _name;
    rx::launcher::TextBlobStore _store;
    Loaded _files;
    std::string _fallback;
    rx::launcher::env::Plan _plan;
    rx::launcher::Table _table;
    std::vector<std::vector<SettingId>> _sections;
    NSTimer* _promptTimer;
    SettingId _promptSetting;
    NSString* _promptMessage;
    bool _dirty;
}
@end

@implementation RXLauncherSettingsViewController

- (instancetype)initWithTitleId:(NSString*)titleId name:(NSString*)name root:(NSString*)root {
    if ((self = [super initWithStyle:UITableViewStyleInsetGrouped])) {
        _key = [NSString stringWithFormat:@"RXLauncherSettings.%@", GameName(titleId)];
        _name = [name copy];
        _files = LoadEnvFiles(root, titleId);
        _fallback = Bytes(RXLShaderCacheDefaultPath(titleId));
        _store.setBlob(kGame, Bytes([NSUserDefaults.standardUserDefaults stringForKey:_key]));
    }
    return self;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    self.tableView.backgroundColor = UIColor.blackColor;
    self.tableView.cellLayoutMarginsFollowReadableWidth = YES;
    self.title = @"启动前设置";
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"返回" style:UIBarButtonItemStylePlain target:self action:@selector(back)];
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithTitle:@"已保存" style:UIBarButtonItemStyleDone target:self action:@selector(save)];
    [self.tableView registerClass:[UITableViewCell class] forCellReuseIdentifier:@"row"];
    self.tableView.tableHeaderView = [self header];
    self.tableView.tableFooterView = [self footer];
    [self rebuild];
}

- (CGFloat)contentWidth {
    return std::min(UIScreen.mainScreen.bounds.size.width, static_cast<CGFloat>(690)) - 64;
}

- (UIView*)header {
    UILabel* label = [[UILabel alloc] init];
    label.text = [NSString stringWithFormat:@"%@\n这里的选择在游戏启动时生效。改动要在点「保存」或「开始游戏」后才会保留。", _name ?: @""];
    label.numberOfLines = 0;
    label.font = [UIFont systemFontOfSize:13];
    label.textColor = UIColor.systemGrayColor;
    const CGFloat width = self.contentWidth;
    const CGSize size = [label sizeThatFits:CGSizeMake(width, 0)];
    label.frame = CGRectMake(32, 8, width, size.height);
    UIView* header = [[UIView alloc] initWithFrame:CGRectMake(0, 0, width + 64, size.height + 16)];
    [header addSubview:label];
    return header;
}

- (UIView*)footer {
    UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
    [button setTitle:@"开始游戏" forState:UIControlStateNormal];
    button.titleLabel.font = [UIFont systemFontOfSize:20 weight:UIFontWeightBold];
    [button addTarget:self action:@selector(start) forControlEvents:UIControlEventTouchUpInside];
    const CGFloat width = self.contentWidth;
    button.frame = CGRectMake(32, 12, width, 52);
    UIView* footer = [[UIView alloc] initWithFrame:CGRectMake(0, 0, width + 64, 76)];
    [footer addSubview:button];
    return footer;
}

- (void)rebuild {
    const std::optional<std::string> stored = _store.blob(kGame);
    _plan = Compose(_files, stored ? std::string_view(*stored) : std::string_view{}, _fallback);
    _table = rx::launcher::Model(_store).table(kGame);
    _sections.clear();
    if (rx::launcher::env::InvalidLineCount(_plan) > 0 || rx::launcher::env::WarningCount(_plan) > 0) _sections.push_back({kProblems});
    _sections.push_back({SettingId::Language, SettingId::Rumble, SettingId::FpsLimit});
    _sections.push_back({SettingId::Upscale, SettingId::FsrSharpness});
    _sections.push_back({SettingId::PresentMode, SettingId::Aspect, SettingId::ShaderCacheDir, kEnvHelp});
    _sections.push_back({kReset});
    [self.tableView reloadData];
}

- (void)markDirty {
    _dirty = true;
    self.navigationItem.rightBarButtonItem.title = @"保存";
}

- (void)save {
    const std::optional<std::string> stored = _store.blob(kGame);
    [NSUserDefaults.standardUserDefaults setObject:(stored ? Text(*stored) : @"") forKey:_key];
    _dirty = false;
    self.navigationItem.rightBarButtonItem.title = @"已保存";
    [self rebuild];
}

- (void)back {
    [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)start {
    [self save];
    void (^launch)(void) = self.launch;
    [self dismissViewControllerAnimated:NO completion:^{
        if (launch) launch();
    }];
}

- (void)reset {
    rx::launcher::Model(_store).reset(kGame);
    [self save];
}

- (void)confirmReset {
    __weak RXLauncherSettingsViewController* weakSelf = self;
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"恢复默认？" message:@"会清掉这个游戏在这里的全部选择，env.txt 里的设置不受影响。" preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"恢复默认" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) { [weakSelf reset]; }]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (NSString*)promptTitle:(SettingId)setting {
    switch (setting) {
        case SettingId::Language: return @"输入语言编号（0–30）";
        case SettingId::Rumble: return @"输入震动强度（0–100）";
        default: return @"输入帧率上限（每秒帧数，0 为不限）";
    }
}

- (void)applyNumber:(SettingId)setting text:(NSString*)text {
    const rx::launcher::SetResult result = rx::launcher::Model(_store).set(kGame, setting, Bytes(text));
    if (!result.ok) {
        _promptSetting = setting;
        _promptMessage = Text(result.error);
        _promptTimer = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(promptAgain:) userInfo:nil repeats:NO];
        [[NSRunLoop mainRunLoop] addTimer:_promptTimer forMode:NSRunLoopCommonModes];
        return;
    }
    if (result.changed) [self markDirty];
    [self rebuild];
}

- (void)promptAgain:(NSTimer*)timer {
    [self promptNumber:_promptSetting message:_promptMessage];
}

- (void)promptNumber:(SettingId)setting message:(NSString*)message {
    const std::string current = _table.entries[static_cast<std::size_t>(setting)].value;
    __block UITextField* input = nil;
    __weak RXLauncherSettingsViewController* weakSelf = self;
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:[self promptTitle:setting] message:message preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.keyboardType = setting == SettingId::FpsLimit ? UIKeyboardTypeDecimalPad : UIKeyboardTypeNumberPad;
        field.text = setting == SettingId::Language && current == "auto" ? @"" : Text(current);
        field.clearButtonMode = UITextFieldViewModeWhileEditing;
        input = field;
    }];
    [alert addAction:[UIAlertAction actionWithTitle:@"取消" style:UIAlertActionStyleCancel handler:nil]];
    [alert addAction:[UIAlertAction actionWithTitle:@"好" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [weakSelf applyNumber:setting text:input.text]; }]];
    [self presentViewController:alert animated:YES completion:nil];
}

- (void)choose:(SettingId)setting index:(NSInteger)index {
    bool custom = false;
    NSArray<NSString*>* titles = ChoiceTitles(setting, &custom);
    if (index < 0 || static_cast<NSUInteger>(index) >= titles.count) return;
    if (custom && static_cast<NSUInteger>(index) == titles.count - 1) {
        [self promptNumber:setting message:nil];
        return;
    }
    const rx::launcher::KeyInfo& info = rx::launcher::Info(setting);
    std::string_view value;
    switch (setting) {
        case SettingId::Language: {
            static constexpr std::string_view named[]{"auto", "0", "1", "10", "11", "21", "30"};
            value = index < 7 ? named[static_cast<std::size_t>(index)] : info.def;
            break;
        }
        case SettingId::Rumble:
        case SettingId::FpsLimit:
            value = info.presets[static_cast<std::size_t>(index)].value;
            break;
        default:
            value = info.choices[static_cast<std::size_t>(index)].value;
            break;
    }
    const rx::launcher::SetResult result = rx::launcher::Model(_store).set(kGame, setting, value);
    if (result.changed) [self markDirty];
    [self rebuild];
}

- (void)showChoices:(SettingId)setting {
    bool custom = false;
    NSArray<NSString*>* titles = ChoiceTitles(setting, &custom);
    const std::string& value = _table.entries[static_cast<std::size_t>(setting)].value;
    NSInteger current = NSNotFound;
    const rx::launcher::KeyInfo& info = rx::launcher::Info(setting);
    switch (setting) {
        case SettingId::Language: {
            static constexpr std::string_view named[]{"auto", "0", "1", "10", "11", "21", "30"};
            const auto found = std::find(std::begin(named), std::end(named), value);
            current = found == std::end(named) ? static_cast<NSInteger>(titles.count) - 1 : static_cast<NSInteger>(found - std::begin(named));
            break;
        }
        case SettingId::Rumble:
        case SettingId::FpsLimit: {
            const auto found = std::find_if(info.presets.begin(), info.presets.end(), [&](const rx::launcher::Choice& preset) { return preset.value == value; });
            current = found == info.presets.end() ? static_cast<NSInteger>(titles.count) - 1 : static_cast<NSInteger>(found - info.presets.begin());
            break;
        }
        default: {
            const auto found = std::find_if(info.choices.begin(), info.choices.end(), [&](const rx::launcher::Choice& choice) { return choice.value == value; });
            current = found == info.choices.end() ? NSNotFound : static_cast<NSInteger>(found - info.choices.begin());
            break;
        }
    }
    __weak RXLauncherSettingsViewController* weakSelf = self;
    RXLauncherListController* list = [[RXLauncherListController alloc] init];
    list.rowTitle = Text(info.label);
    list.titles = titles;
    list.current = current;
    list.pick = ^(NSInteger index) { [weakSelf choose:setting index:index]; };
    [self.navigationController pushViewController:list animated:YES];
}

- (void)showProblems {
    NSMutableArray<NSString*>* titles = [NSMutableArray array];
    NSMutableArray<NSString*>* details = [NSMutableArray array];
    const auto append = [&](const rx::launcher::envfile::Result& result, NSString* file) {
        for (const rx::launcher::envfile::Problem& problem : result.invalid) {
            [titles addObject:[NSString stringWithFormat:@"%@ 第 %lu 行：%@", file, static_cast<unsigned long>(problem.line), Text(problem.text)]];
            [details addObject:Text(problem.reason)];
        }
        for (const rx::launcher::envfile::Notice& notice : result.warnings) {
            [titles addObject:[NSString stringWithFormat:@"警告：%@ 第 %lu 行（%@）", file, static_cast<unsigned long>(notice.line), Text(notice.name)]];
            [details addObject:Text(notice.reason)];
        }
    };
    append(_plan.global, @"全局 env.txt");
    if (!_plan.gameIsGlobal) append(_plan.game, @"本游戏 env.txt");
    RXLauncherListController* list = [[RXLauncherListController alloc] init];
    list.rowTitle = @"env.txt";
    list.titles = titles;
    list.details = details;
    list.current = NSNotFound;
    [self.navigationController pushViewController:list animated:YES];
}

- (void)sharpnessChanged:(UISlider*)slider {
    const float stepped = std::round(slider.value * 10.0f) / 10.0f;
    slider.value = stepped;
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", static_cast<double>(stepped));
    const rx::launcher::SetResult result = rx::launcher::Model(_store).set(kGame, SettingId::FsrSharpness, text);
    if (result.changed) [self markDirty];
    UIView* view = slider;
    while (view != nil && ![view isKindOfClass:[UITableViewCell class]]) view = view.superview;
    UITableViewCell* cell = (UITableViewCell*)view;
    UIListContentConfiguration* content = [(UIListContentConfiguration*)cell.contentConfiguration copy];
    content.secondaryText = [NSString stringWithUTF8String:text];
    cell.contentConfiguration = content;
}

- (void)cacheDirChanged:(UITextField*)field {
    const rx::launcher::SetResult result = rx::launcher::Model(_store).set(kGame, SettingId::ShaderCacheDir, Bytes(field.text));
    if (result.changed) [self markDirty];
}

- (void)cacheDirDefault {
    const rx::launcher::SetResult result = rx::launcher::Model(_store).set(kGame, SettingId::ShaderCacheDir, "");
    if (result.changed) [self markDirty];
    [self rebuild];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
    return static_cast<NSInteger>(_sections.size());
}

- (NSInteger)tableView:(UITableView*)tableView numberOfRowsInSection:(NSInteger)section {
    return static_cast<NSInteger>(_sections[static_cast<std::size_t>(section)].size());
}

- (NSString*)tableView:(UITableView*)tableView titleForHeaderInSection:(NSInteger)section {
    const std::vector<SettingId>& rows = _sections[static_cast<std::size_t>(section)];
    if (rows.empty()) return nil;
    switch (rows.front()) {
        case kProblems: return @"env.txt";
        case SettingId::Language: return @"基本";
        case SettingId::Upscale: return @"画面";
        case SettingId::PresentMode: return @"高级";
        default: return nil;
    }
}

- (NSString*)tableView:(UITableView*)tableView titleForFooterInSection:(NSInteger)section {
    const std::vector<SettingId>& rows = _sections[static_cast<std::size_t>(section)];
    if (rows.empty()) return nil;
    switch (rows.front()) {
        case SettingId::PresentMode: return @"fifo 之外的呈现模式是实验项：若游戏启动后立即退出，请改回 fifo。";
        case kReset: return @"恢复默认会清掉这个游戏在这里的全部选择，env.txt 里的设置不受影响。";
        default: return nil;
    }
}

- (UITableViewCell*)tableView:(UITableView*)tableView cellForRowAtIndexPath:(NSIndexPath*)indexPath {
    UITableViewCell* cell = [tableView dequeueReusableCellWithIdentifier:@"row" forIndexPath:indexPath];
    const SettingId setting = _sections[static_cast<std::size_t>(indexPath.section)][static_cast<std::size_t>(indexPath.row)];
    cell.accessoryView = nil;
    cell.accessoryType = UITableViewCellAccessoryNone;
    cell.selectionStyle = UITableViewCellSelectionStyleDefault;
    UIListContentConfiguration* content = [UIListContentConfiguration valueCellConfiguration];
    content.textProperties.color = UIColor.whiteColor;
    content.secondaryTextProperties.color = UIColor.systemGrayColor;
    if (setting == kProblems) {
        const std::size_t invalid = rx::launcher::env::InvalidLineCount(_plan);
        content.text = invalid > 0 ? [NSString stringWithFormat:@"env.txt 有 %lu 行无法使用", static_cast<unsigned long>(invalid)]
                                   : [NSString stringWithFormat:@"env.txt 有 %lu 条警告", static_cast<unsigned long>(rx::launcher::env::WarningCount(_plan))];
        content.textProperties.color = UIColor.systemRedColor;
        cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    } else if (setting == kEnvHelp) {
        content.text = @"也可以在「文件」app 的 RecompileX 文件夹里新建 env.txt，每行一个设置；文件里的值优先于这里的选择。";
        content.textProperties.color = UIColor.systemGrayColor;
        content.textProperties.font = [UIFont systemFontOfSize:13];
        content.textProperties.numberOfLines = 0;
        cell.selectionStyle = UITableViewCellSelectionStyleNone;
    } else if (setting == kReset) {
        content.text = @"恢复默认";
        content.textProperties.color = UIColor.systemRedColor;
    } else {
        const rx::launcher::KeyInfo& info = rx::launcher::Info(setting);
        const bool locked = rx::launcher::env::FileLocks(_plan, setting);
        content.text = Text(info.label);
        content.secondaryText = locked ? @"（由 env.txt 设置）" : [self valueText:setting];
        if (locked) {
            content.textProperties.color = UIColor.systemGrayColor;
            cell.selectionStyle = UITableViewCellSelectionStyleNone;
        } else if (setting == SettingId::FsrSharpness) {
            UISlider* slider = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 220, 31)];
            slider.minimumValue = 0;
            slider.maximumValue = 2;
            slider.continuous = YES;
            [slider addTarget:self action:@selector(sharpnessChanged:) forControlEvents:UIControlEventValueChanged];
            slider.value = static_cast<float>(std::atof(_table.entries[static_cast<std::size_t>(setting)].value.c_str()));
            const bool editable = _table.entries[static_cast<std::size_t>(SettingId::Upscale)].value == "fsr";
            slider.enabled = editable;
            if (!editable) {
                content.secondaryText = @"先选择 FSR 1";
                content.textProperties.color = UIColor.systemGrayColor;
            }
            cell.accessoryView = slider;
        } else if (setting == SettingId::ShaderCacheDir) {
            const std::string& value = _table.entries[static_cast<std::size_t>(setting)].value;
            UITextField* field = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 300, 32)];
            field.text = value.empty() ? @"" : Text(value);
            NSString* full = Text(_fallback);
            NSString* documents = DocumentsPath();
            field.placeholder = [NSString stringWithFormat:@"默认：%@", [full hasPrefix:documents] ? [@"Documents" stringByAppendingString:[full substringFromIndex:documents.length]] : full];
            field.clearButtonMode = UITextFieldViewModeWhileEditing;
            field.borderStyle = UITextBorderStyleRoundedRect;
            field.returnKeyType = UIReturnKeyDone;
            field.font = [UIFont systemFontOfSize:15];
            field.adjustsFontSizeToFitWidth = YES;
            [field addTarget:self action:@selector(cacheDirChanged:) forControlEvents:UIControlEventEditingChanged];
            UIButton* reset = [UIButton buttonWithType:UIButtonTypeSystem];
            [reset setTitle:@"使用默认位置" forState:UIControlStateNormal];
            [reset addTarget:self action:@selector(cacheDirDefault) forControlEvents:UIControlEventTouchUpInside];
            UIStackView* accessory = [[UIStackView alloc] initWithArrangedSubviews:@[field, reset]];
            accessory.axis = UILayoutConstraintAxisHorizontal;
            accessory.alignment = UIStackViewAlignmentCenter;
            accessory.spacing = 8;
            accessory.frame = CGRectMake(0, 0, 300 + 8 + 110, 34);
            cell.accessoryView = accessory;
        }
    }
    cell.contentConfiguration = content;
    return cell;
}

- (void)tableView:(UITableView*)tableView didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
    [tableView deselectRowAtIndexPath:indexPath animated:YES];
    const SettingId setting = _sections[static_cast<std::size_t>(indexPath.section)][static_cast<std::size_t>(indexPath.row)];
    if (setting == kProblems) {
        [self showProblems];
        return;
    }
    if (setting == kReset) {
        [self confirmReset];
        return;
    }
    if (setting == kEnvHelp || static_cast<std::size_t>(setting) >= kSettingCount) return;
    if (rx::launcher::env::FileLocks(_plan, setting)) return;
    switch (setting) {
        case SettingId::FsrSharpness:
        case SettingId::ShaderCacheDir:
            return;
        default:
            [self showChoices:setting];
            return;
    }
}

- (NSString*)valueText:(SettingId)setting {
    return ValueText(setting, _table.entries[static_cast<std::size_t>(setting)].value);
}

@end

