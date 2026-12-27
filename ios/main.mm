// Sonic Colors Recompiled for iPhone and iPad.
//
// A start screen with the settings, the Metal view the runtime draws into, and
// touch controls on top. The game's code is a signed library inside the app;
// its data is the user's own disc, copied to Documents/game.

#import <AVFoundation/AVFoundation.h>
#import <GameController/GameController.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include "frontend_config.hpp"
#include "ios_host.hpp"
#include "moderngekko/runtime.hpp"
#include "settings_table.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>

extern "C" void SDL_SetMainReady(void);

// SDL keeps these in its video code, which is left out because only its
// controller support is used.
extern "C" bool SDL_IsIPad(void) {
  return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
}
extern "C" bool SDL_IsAppleTV(void) { return false; }

namespace fe = moderngekko::frontend;
namespace host = moderngekko::ios;
using host::Control;

static NSString *T(NSString *english, NSString *german) {
  static const bool is_german =
      [NSLocale.preferredLanguages.firstObject hasPrefix:@"de"];
  return is_german ? german : english;
}

static std::filesystem::path DocumentsPath(const char *name) {
  NSURL *url = [NSFileManager.defaultManager
      URLsForDirectory:NSDocumentDirectory
             inDomains:NSUserDomainMask].firstObject;
  return std::filesystem::path(url.fileSystemRepresentation) / name;
}

// ---------------------------------------------------------------------------
// Settings shared by the start screen and the pause menu
// ---------------------------------------------------------------------------

static fe::ConfigResult g_settings;
static std::unique_ptr<moderngekko::Runtime> g_runtime;

// The touch controls are the phone's own, so they are kept apart from config.ini.
struct TouchSettings {
  float opacity = 0.45f;
  float scale = 1;
  bool haptics = true;
  bool always = false;  // also with a controller connected
  bool all = false;     // also the buttons the game has no use for
};
static TouchSettings g_touch;

static NSString *Str(const std::string &text) { return @(text.c_str()); }
static NSString *Str(const fe::Text &text) { return T(@(text.english), @(text.german)); }
static bool German() { return [T(@"en", @"de") isEqualToString:@"de"]; }

struct Profile {
  float scale;
  const char *anti_aliasing;
  int anisotropy;
};
// Battery, Balanced, Quality. The phone's screen is far sharper than the
// game's artwork, so three quarters of its resolution already looks clean.
static constexpr std::array<Profile, 3> kProfiles{{
    {0.5f, "None", 1}, {0.75f, "None", 4}, {1.0f, "MSAAx4", 16}}};

static int CurrentProfile() {
  for (int i = 0; i < 3; ++i)
    if (g_settings.resolution_scale == kProfiles[i].scale &&
        g_settings.anti_aliasing == kProfiles[i].anti_aliasing &&
        g_settings.anisotropic_filtering == kProfiles[i].anisotropy)
      return i;
  return UISegmentedControlNoSegment;
}

static void ApplyProfile(int index) {
  g_settings.resolution_scale = kProfiles[index].scale;
  g_settings.anti_aliasing = kProfiles[index].anti_aliasing;
  g_settings.anisotropic_filtering = kProfiles[index].anisotropy;
}

static moderngekko::GraphicsSettings MakeGraphicsSettings() {
  moderngekko::GraphicsSettings graphics;
  graphics.backend = "Metal";
  graphics.internal_resolution_scale = g_settings.resolution_scale;
  graphics.anti_aliasing = g_settings.anti_aliasing;
  graphics.aspect_ratio = g_settings.aspect_ratio;
  graphics.anisotropic_filtering = g_settings.anisotropic_filtering;
  graphics.graphics_mods = g_settings.graphics_mods;
  graphics.custom_textures = g_settings.custom_textures;
  return graphics;
}

static void SaveSettings();

static void LoadSettings() {
  const std::filesystem::path user = DocumentsPath("user");
  std::error_code ec;
  std::filesystem::create_directories(user, ec);
  const bool first_start = !std::filesystem::exists(user / "config.ini", ec);
  g_settings = fe::LoadConfig(user, true);
  if (!g_settings)
    g_settings = {};
  g_settings.graphics_backend = "Metal";
  if (first_start) {
    ApplyProfile(1);
    SaveSettings();
  }
  NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
  [defaults registerDefaults:@{
    @"touchOpacity" : @(g_touch.opacity),
    @"touchScale" : @(g_touch.scale),
    @"touchHaptics" : @(g_touch.haptics),
    @"touchAlways" : @(g_touch.always),
    @"touchAll" : @(g_touch.all)
  }];
  g_touch.opacity = [defaults floatForKey:@"touchOpacity"];
  g_touch.scale = [defaults floatForKey:@"touchScale"];
  g_touch.haptics = [defaults boolForKey:@"touchHaptics"];
  g_touch.always = [defaults boolForKey:@"touchAlways"];
  g_touch.all = [defaults boolForKey:@"touchAll"];
}

static void ApplySettings() {
  if (g_runtime) {
    g_runtime->UpdateGraphics(MakeGraphicsSettings(), g_settings.show_stats);
    g_runtime->UpdateTuning(g_settings.tuning);
  }
}

// Changes settings as in the menu, but only until the app ends. LINES are as in config.ini.
static void ChangeSettingsForTest(NSArray<NSString *> *lines) {
  const std::filesystem::path directory =
      std::filesystem::path(NSTemporaryDirectory().UTF8String) / "test-settings";
  std::error_code ignored;
  std::filesystem::create_directories(directory, ignored);
  std::string error;
  if (!fe::SaveConfig(directory, g_settings, &error))
    return;
  std::ofstream(directory / "config.ini", std::ios::app)
      << '\n' << [lines componentsJoinedByString:@"\n"].UTF8String << '\n';
  fe::ConfigResult changed = fe::LoadConfig(directory, false);
  if (changed.error.empty())
    g_settings = std::move(changed);
  else
    NSLog(@"unknown setting: %s", changed.error.c_str());
  ApplySettings();
}

static void SaveSettings() {
  std::string error;
  if (!fe::SaveConfig(DocumentsPath("user"), g_settings, &error))
    NSLog(@"could not save settings: %s", error.c_str());
  NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
  [defaults setFloat:g_touch.opacity forKey:@"touchOpacity"];
  [defaults setFloat:g_touch.scale forKey:@"touchScale"];
  [defaults setBool:g_touch.haptics forKey:@"touchHaptics"];
  [defaults setBool:g_touch.always forKey:@"touchAlways"];
  [defaults setBool:g_touch.all forKey:@"touchAll"];
  ApplySettings();
}

// ---------------------------------------------------------------------------
// Settings screens
// ---------------------------------------------------------------------------

@class SettingsPage;

@interface SettingsRow : NSObject
@property(nonatomic, copy) NSString *title;
@property(nonatomic, copy) NSString *help;
@property(nonatomic, copy) NSString *value;              // shown on the right
@property(nonatomic, copy) UIView *(^control)(void);     // or a control instead
@property(nonatomic, copy) void (^action)(SettingsPage *page);  // on tap
@property(nonatomic) BOOL opensPage;
@end
@implementation SettingsRow
@end

@interface SettingsGroup : NSObject
@property(nonatomic, copy) NSString *title;
@property(nonatomic, copy) NSString *footer;
@property(nonatomic, copy) NSArray<SettingsRow *> *rows;
@end
@implementation SettingsGroup
@end

static SettingsGroup *Group(NSString *title, NSArray<SettingsRow *> *rows, NSString *footer = nil) {
  SettingsGroup *group = [SettingsGroup new];
  group.title = title;
  group.rows = rows;
  group.footer = footer;
  return group;
}

// A list that builds its rows anew on every refresh, so that they always show
// the current settings.
@interface SettingsPage : UITableViewController
@property(nonatomic, copy) NSArray<SettingsGroup *> *(^build)(void);
@property(nonatomic, copy) void (^onClose)(void);
- (void)refresh;
@end

@implementation SettingsPage {
  NSArray<SettingsGroup *> *_groups;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  __weak SettingsPage *weak = self;
  self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                    primaryAction:[UIAction actionWithHandler:^(UIAction *) {
             SettingsPage *strong = weak;
             [strong.navigationController dismissViewControllerAnimated:YES
                                                             completion:strong.onClose];
           }]];
}

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];
  [self refresh];
}

- (void)refresh {
  _groups = self.build();
  [self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)table { return _groups.count; }
- (NSInteger)tableView:(UITableView *)table numberOfRowsInSection:(NSInteger)section {
  return _groups[section].rows.count;
}
- (NSString *)tableView:(UITableView *)table titleForHeaderInSection:(NSInteger)section {
  return _groups[section].title;
}
- (NSString *)tableView:(UITableView *)table titleForFooterInSection:(NSInteger)section {
  return _groups[section].footer;
}

- (UITableViewCell *)tableView:(UITableView *)table
         cellForRowAtIndexPath:(NSIndexPath *)path {
  SettingsRow *row = _groups[path.section].rows[path.row];
  UITableViewCell *cell =
      [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
  UIListContentConfiguration *content = row.value
                                            ? UIListContentConfiguration.valueCellConfiguration
                                            : UIListContentConfiguration.subtitleCellConfiguration;
  content.text = row.title;
  content.secondaryText = row.value ?: row.help;
  if (!row.value)
    content.secondaryTextProperties.color = UIColor.secondaryLabelColor;
  cell.contentConfiguration = content;
  if (row.control)
    cell.accessoryView = row.control();
  else if (row.opensPage)
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  cell.selectionStyle =
      row.action ? UITableViewCellSelectionStyleDefault : UITableViewCellSelectionStyleNone;
  return cell;
}

- (void)tableView:(UITableView *)table didSelectRowAtIndexPath:(NSIndexPath *)path {
  [table deselectRowAtIndexPath:path animated:YES];
  SettingsRow *row = _groups[path.section].rows[path.row];
  if (row.action)
    row.action(self);
}
@end

static SettingsPage *MakePage(NSString *title, NSArray<SettingsGroup *> *(^build)(void)) {
  SettingsPage *page = [[SettingsPage alloc] initWithStyle:UITableViewStyleInsetGrouped];
  page.title = title;
  page.build = build;
  return page;
}

// Runs CHANGE, saves, and shows the new state: a profile follows the single
// values and the other way round.
static void ChangeSetting(UIResponder *source, void (^change)(void)) {
  change();
  SaveSettings();
  while (source && ![source isKindOfClass:SettingsPage.class])
    source = source.nextResponder;
  [(SettingsPage *)source refresh];
}

static SettingsRow *SegmentsRow(NSString *title, NSString *help, NSArray<NSString *> *labels,
                                NSInteger selected, void (^change)(NSInteger)) {
  SettingsRow *row = [SettingsRow new];
  row.title = title;
  row.help = help;
  row.control = ^UIView * {
    UISegmentedControl *control = [[UISegmentedControl alloc] initWithItems:labels];
    control.selectedSegmentIndex = selected;
    [control addAction:[UIAction actionWithHandler:^(UIAction *action) {
               UISegmentedControl *sender = action.sender;
               ChangeSetting(sender, ^{ change(sender.selectedSegmentIndex); });
             }]
        forControlEvents:UIControlEventValueChanged];
    return control;
  };
  return row;
}

static SettingsRow *ToggleRow(NSString *title, NSString *help, BOOL on, void (^change)(BOOL)) {
  SettingsRow *row = [SettingsRow new];
  row.title = title;
  row.help = help;
  row.control = ^UIView * {
    UISwitch *control = [UISwitch new];
    control.on = on;
    [control addAction:[UIAction actionWithHandler:^(UIAction *action) {
               change(((UISwitch *)action.sender).on);
               SaveSettings();
             }]
        forControlEvents:UIControlEventValueChanged];
    return control;
  };
  return row;
}

// A slider for whole percentages with its value beside it.
static SettingsRow *SliderRow(NSString *title, NSString *help, fe::Range range, int value,
                              void (^change)(int)) {
  SettingsRow *row = [SettingsRow new];
  row.title = title;
  row.help = help;
  row.control = ^UIView * {
    UIView *view = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 300, 34)];
    UILabel *label = [[UILabel alloc] initWithFrame:CGRectMake(240, 0, 60, 34)];
    label.textAlignment = NSTextAlignmentRight;
    label.textColor = UIColor.secondaryLabelColor;
    label.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightRegular];
    label.text = [NSString stringWithFormat:@"%d %%", value];
    UISlider *slider = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 236, 34)];
    slider.minimumValue = range.minimum;
    slider.maximumValue = range.maximum;
    slider.value = value;
    slider.accessibilityLabel = title;
    __block int current = value;
    [slider addAction:[UIAction actionWithHandler:^(UIAction *action) {
              UISlider *sender = action.sender;
              const int stepped =
                  range.minimum +
                  (int)lroundf((sender.value - range.minimum) / range.step) * range.step;
              if (stepped != current) {
                current = stepped;
                label.text = [NSString stringWithFormat:@"%d %%", stepped];
                change(stepped);
              }
              // Dragging only previews the number; letting go saves it.
              if (!sender.tracking)
                SaveSettings();
            }]
        forControlEvents:UIControlEventValueChanged];
    [slider addAction:[UIAction actionWithHandler:^(UIAction *) { SaveSettings(); }]
        forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside |
                         UIControlEventTouchCancel];
    [view addSubview:slider];
    [view addSubview:label];
    return view;
  };
  return row;
}

static SettingsRow *ActionRow(NSString *title, NSString *value, void (^action)(SettingsPage *)) {
  SettingsRow *row = [SettingsRow new];
  row.title = title;
  row.value = value;
  row.action = action;
  return row;
}

static SettingsRow *PageRow(NSString *title, NSArray<SettingsGroup *> *(^build)(void)) {
  SettingsRow *row = ActionRow(title, nil, ^(SettingsPage *page) {
    SettingsPage *next = MakePage(title, build);
    next.onClose = page.onClose;
    [page.navigationController pushViewController:next animated:YES];
  });
  row.opensPage = YES;
  return row;
}

static NSArray<SettingsRow *> *TableRows(fe::Section section) {
  NSMutableArray<SettingsRow *> *rows = [NSMutableArray new];
  moderngekko::Tuning &tuning = g_settings.tuning;
  for (const fe::Setting &setting : fe::Settings()) {
    if (setting.section != section)
      continue;
    NSString *title = Str(setting.label);
    NSString *help = setting.help.english ? Str(setting.help) : nil;
    if (const auto *flag = std::get_if<bool moderngekko::Tuning::*>(&setting.member)) {
      const auto member = *flag;
      [rows addObject:ToggleRow(title, help, tuning.*member,
                                ^(BOOL on) { g_settings.tuning.*member = on; })];
    } else if (const auto *number = std::get_if<int moderngekko::Tuning::*>(&setting.member)) {
      const auto member = *number;
      [rows addObject:SliderRow(title, help, setting.range, tuning.*member,
                                ^(int value) { g_settings.tuning.*member = value; })];
    } else {
      const auto member = std::get<std::string moderngekko::Tuning::*>(setting.member);
      const std::span<const fe::Choice> choices = setting.choices;
      NSMutableArray<NSString *> *labels = [NSMutableArray new];
      NSInteger selected = UISegmentedControlNoSegment;
      for (const fe::Choice &choice : choices) {
        if (tuning.*member == choice.value)
          selected = labels.count;
        [labels addObject:Str(choice.label)];
      }
      [rows addObject:SegmentsRow(title, help, labels, selected, ^(NSInteger i) {
              g_settings.tuning.*member = choices[i].value;
            })];
    }
  }
  return rows;
}

// Position of the current value in a list of choices, or no selection.
template <typename Value, size_t N>
static NSInteger IndexOf(const std::array<Value, N> &choices, const Value &value) {
  for (size_t i = 0; i < N; ++i)
    if (choices[i] == value)
      return i;
  return UISegmentedControlNoSegment;
}

// ---------------------------------------------------------------------------
// Binding controller buttons
// ---------------------------------------------------------------------------

// The control that is held right now, named as in moderngekko/tuning.hpp.
static std::string PressedControl() {
  for (GCController *controller in GCController.controllers) {
    GCExtendedGamepad *pad = controller.extendedGamepad;
    if (!pad)
      continue;
    const std::pair<GCControllerButtonInput *, const char *> buttons[] = {
        {pad.buttonA, "Button S"},           {pad.buttonB, "Button E"},
        {pad.buttonX, "Button W"},           {pad.buttonY, "Button N"},
        {pad.leftShoulder, "Shoulder L"},    {pad.rightShoulder, "Shoulder R"},
        {pad.leftTrigger, "Trigger L"},      {pad.rightTrigger, "Trigger R"},
        {pad.leftThumbstickButton, "Thumb L"}, {pad.rightThumbstickButton, "Thumb R"},
        {pad.buttonMenu, "Start"},           {pad.buttonOptions, "Back"},
        {pad.dpad.up, "Pad N"},              {pad.dpad.down, "Pad S"},
        {pad.dpad.left, "Pad W"},            {pad.dpad.right, "Pad E"},
        {pad.leftThumbstick.up, "Left Y+"},  {pad.leftThumbstick.down, "Left Y-"},
        {pad.leftThumbstick.left, "Left X-"}, {pad.leftThumbstick.right, "Left X+"},
        {pad.rightThumbstick.up, "Right Y+"}, {pad.rightThumbstick.down, "Right Y-"},
        {pad.rightThumbstick.left, "Right X-"}, {pad.rightThumbstick.right, "Right X+"},
        {controller.physicalInputProfile.buttons[GCInputXboxPaddleOne], "Paddle 1"},
        {controller.physicalInputProfile.buttons[GCInputXboxPaddleTwo], "Paddle 2"},
        {controller.physicalInputProfile.buttons[GCInputXboxPaddleThree], "Paddle 3"},
        {controller.physicalInputProfile.buttons[GCInputXboxPaddleFour], "Paddle 4"},
    };
    for (const auto &[button, name] : buttons)
      if (button.value > 0.6f)
        return name;
  }
  return {};
}

// Asks for a button. Its state is read regularly instead of through a handler,
// because the game's own input code may have installed one.
static void CaptureButton(SettingsPage *page, const fe::ActionInfo &info) {
  const moderngekko::Action action = info.action;
  const BOOL connected = GCController.controllers.count > 0;
  UIAlertController *alert = [UIAlertController
      alertControllerWithTitle:Str(info.label)
                       message:connected
                                   ? T(@"Press a button or move a stick on the controller.",
                                       @"Taste auf dem Controller drücken oder Stick bewegen.")
                                   : T(@"Connect a controller first.",
                                       @"Zuerst einen Controller verbinden.")
                preferredStyle:UIAlertControllerStyleAlert];
  __block NSTimer *timer = nil;
  __weak SettingsPage *weak = page;
  void (^bind)(std::string) = ^(std::string control) {
    [timer invalidate];
    fe::BindControl(&g_settings.tuning.gamepad, action, control);
    SaveSettings();
    [weak refresh];
  };
  [alert addAction:[UIAlertAction actionWithTitle:T(@"Leave unset", @"Nicht belegen")
                                            style:UIAlertActionStyleDestructive
                                          handler:^(UIAlertAction *) { bind({}); }]];
  [alert addAction:[UIAlertAction actionWithTitle:T(@"Cancel", @"Abbrechen")
                                            style:UIAlertActionStyleCancel
                                          handler:^(UIAlertAction *) { [timer invalidate]; }]];
  __weak UIAlertController *weak_alert = alert;
  // Whatever opened this dialog may still be held.
  __block BOOL released = NO;
  [page presentViewController:alert animated:YES completion:nil];
  timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60
                                          repeats:YES
                                            block:^(NSTimer *running) {
                                              UIAlertController *strong = weak_alert;
                                              if (!strong) {
                                                [running invalidate];
                                                return;
                                              }
                                              const std::string control = PressedControl();
                                              if (control.empty()) {
                                                released = YES;
                                              } else if (released) {
                                                bind(control);
                                                [strong dismissViewControllerAnimated:YES
                                                                           completion:nil];
                                              }
                                            }];
}

static NSArray<SettingsGroup *> *ButtonGroups() {
  NSMutableArray<SettingsRow *> *rows = [NSMutableArray new];
  for (const fe::ActionInfo &info : fe::Actions()) {
    const std::string &control = g_settings.tuning.gamepad[static_cast<size_t>(info.action)];
    const fe::ActionInfo *entry = &info;
    [rows addObject:ActionRow(Str(info.label), Str(fe::ControlLabel(control, German())),
                              ^(SettingsPage *page) { CaptureButton(page, *entry); })];
  }
  return @[
    Group(nil, rows,
          T(@"A button that is already in use swaps places.",
            @"Eine Taste, die schon belegt ist, tauscht den Platz.")),
    Group(nil, @[ ActionRow(T(@"Restore defaults", @"Standard wiederherstellen"), nil,
                            ^(SettingsPage *page) {
                              g_settings.tuning.gamepad = moderngekko::DefaultGamepadBindings();
                              SaveSettings();
                              [page refresh];
                            }) ])
  ];
}

static NSArray<SettingsGroup *> *ControllerGroups() {
  NSMutableArray<NSString *> *names = [NSMutableArray new];
  for (GCController *controller in GCController.controllers)
    [names addObject:controller.vendorName ?: @"Controller"];
  NSString *connected = names.count ? [names componentsJoinedByString:@", "]
                                    : T(@"none", @"keiner");
  NSMutableArray<SettingsRow *> *rows = [NSMutableArray new];
  [rows addObject:ActionRow(T(@"Connected", @"Verbunden"), connected, nil)];
  [rows addObject:PageRow(T(@"Buttons", @"Tastenbelegung"), ^{ return ButtonGroups(); })];
  [rows addObjectsFromArray:TableRows(fe::Section::Controller)];
  return @[ Group(nil, rows) ];
}

// ---------------------------------------------------------------------------
// The pages
// ---------------------------------------------------------------------------

static NSArray<SettingsGroup *> *PictureGroups() {
  static const std::array<float, 5> scales{0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
  static const std::array<std::string, 3> shapes{"Fill", "16:9", "4:3"};
  static const std::array<std::string, 4> smoothing{"None", "MSAAx2", "MSAAx4", "SSAAx4"};
  NSArray<SettingsRow *> *rows = @[
    SegmentsRow(T(@"Resolution", @"Auflösung"), nil,
                @[ @"50 %", @"75 %", @"100 %", @"150 %", @"200 %" ],
                IndexOf(scales, g_settings.resolution_scale),
                ^(NSInteger i) { g_settings.resolution_scale = scales[i]; }),
    SegmentsRow(T(@"Picture shape", @"Bildformat"),
                T(@"Fill shows more of the level instead of stretching the picture.",
                  @"Füllen zeigt mehr vom Level, statt das Bild zu verzerren."),
                @[ T(@"Fill", @"Füllen"), @"16:9", @"4:3" ],
                IndexOf(shapes, g_settings.aspect_ratio),
                ^(NSInteger i) { g_settings.aspect_ratio = shapes[i]; }),
    SegmentsRow(T(@"Edge smoothing", @"Kantenglättung"), nil,
                @[ T(@"Off", @"Aus"), @"2x", @"4x", T(@"4x full", @"4x voll") ],
                IndexOf(smoothing, g_settings.anti_aliasing),
                ^(NSInteger i) { g_settings.anti_aliasing = smoothing[i]; }),
  ];
  return @[ Group(nil, [rows arrayByAddingObjectsFromArray:TableRows(fe::Section::Picture)]) ];
}

static NSArray<SettingsGroup *> *TextureGroups() {
  static const std::array<int, 5> filtering{1, 2, 4, 8, 16};
  NSArray<SettingsRow *> *rows = @[
    ToggleRow(T(@"HD textures", @"HD-Texturen"), nil, g_settings.custom_textures,
              ^(BOOL on) { g_settings.custom_textures = on; }),
    SegmentsRow(T(@"Sharpness at an angle", @"Schärfe auf schrägen Flächen"), nil,
                @[ T(@"Off", @"Aus"), @"2x", @"4x", @"8x", @"16x" ],
                IndexOf(filtering, g_settings.anisotropic_filtering),
                ^(NSInteger i) { g_settings.anisotropic_filtering = filtering[i]; }),
  ];
  return @[ Group(nil, [rows arrayByAddingObjectsFromArray:TableRows(fe::Section::Textures)],
                  T(@"Texture packs go into user/Load/Textures/SNCE8P in this app's folder.",
                    @"Texturpakete gehören im App-Ordner nach user/Load/Textures/SNCE8P.")) ];
}

static NSArray<SettingsGroup *> *PerformanceGroups() {
  NSArray<SettingsRow *> *rows = @[
    ToggleRow(T(@"60 frames per second", @"60 Bilder pro Sekunde"),
              T(@"Changes the next time the game starts.",
                @"Ändert sich beim nächsten Start des Spiels."),
              g_settings.enable_60fps, ^(BOOL on) { g_settings.enable_60fps = on; }),
    ToggleRow(T(@"Show speed", @"Leistung anzeigen"), nil, g_settings.show_stats,
              ^(BOOL on) { g_settings.show_stats = on; }),
  ];
  return
      @[ Group(nil, [rows arrayByAddingObjectsFromArray:TableRows(fe::Section::Performance)]) ];
}

static NSArray<SettingsGroup *> *TouchGroups() {
  return @[ Group(nil, @[
    SliderRow(T(@"Visibility", @"Sichtbarkeit"), nil, {10, 100, 5},
              (int)lroundf(g_touch.opacity * 100),
              ^(int value) { g_touch.opacity = value / 100.0f; }),
    SliderRow(T(@"Size", @"Größe"), nil, {70, 140, 5}, (int)lroundf(g_touch.scale * 100),
              ^(int value) { g_touch.scale = value / 100.0f; }),
    ToggleRow(T(@"Haptics", @"Haptik"), nil, g_touch.haptics,
              ^(BOOL on) { g_touch.haptics = on; }),
    ToggleRow(T(@"Show with a controller too", @"Auch mit Controller zeigen"), nil,
              g_touch.always, ^(BOOL on) { g_touch.always = on; }),
    ToggleRow(T(@"Show Y, L and R", @"Y, L und R zeigen"),
              T(@"The game does not seem to use them.", @"Das Spiel nutzt sie offenbar nicht."),
              g_touch.all, ^(BOOL on) { g_touch.all = on; }),
  ]) ];
}

static NSArray<SettingsGroup *> *MainGroups() {
  SettingsRow *profile = SegmentsRow(
      T(@"Profile", @"Profil"), nil,
      @[ T(@"Battery", @"Akku"), T(@"Balanced", @"Ausgewogen"), T(@"Quality", @"Qualität") ],
      CurrentProfile(), ^(NSInteger i) { ApplyProfile((int)i); });
  NSArray<SettingsRow *> *pages = @[
    PageRow(Str(fe::SectionTitle(fe::Section::Picture)), ^{ return PictureGroups(); }),
    PageRow(Str(fe::SectionTitle(fe::Section::Textures)), ^{ return TextureGroups(); }),
    PageRow(Str(fe::SectionTitle(fe::Section::Performance)), ^{ return PerformanceGroups(); }),
    PageRow(Str(fe::SectionTitle(fe::Section::Controller)), ^{ return ControllerGroups(); }),
    PageRow(T(@"Touch controls", @"Touch-Tasten"), ^{ return TouchGroups(); }),
    PageRow(Str(fe::SectionTitle(fe::Section::Cheats)),
            ^{ return @[ Group(nil, TableRows(fe::Section::Cheats)) ]; }),
  ];
  SettingsRow *reset = ActionRow(
      T(@"Restore defaults", @"Standard wiederherstellen"), nil, ^(SettingsPage *page) {
        UIAlertController *alert = [UIAlertController
            alertControllerWithTitle:T(@"Reset all settings?", @"Alle Einstellungen zurücksetzen?")
                             message:T(@"Your save file is not affected.",
                                       @"Der Spielstand bleibt erhalten.")
                      preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:T(@"Reset", @"Zurücksetzen")
                                                  style:UIAlertActionStyleDestructive
                                                handler:^(UIAlertAction *) {
                                                  g_settings = {};
                                                  g_settings.graphics_backend = "Metal";
                                                  g_touch = {};
                                                  ApplyProfile(1);
                                                  SaveSettings();
                                                  [page refresh];
                                                }]];
        [alert addAction:[UIAlertAction actionWithTitle:T(@"Cancel", @"Abbrechen")
                                                  style:UIAlertActionStyleCancel
                                                handler:nil]];
        [page presentViewController:alert animated:YES completion:nil];
      });
  return @[
    Group(nil, @[ profile ]), Group(nil, pages),
    Group(Str(fe::SectionTitle(fe::Section::Sound)), TableRows(fe::Section::Sound)),
    Group(nil, @[ reset ])
  ];
}

static UINavigationController *MakeSettings(void (^on_close)(void)) {
  SettingsPage *settings = MakePage(T(@"Settings", @"Einstellungen"), ^{ return MainGroups(); });
  settings.onClose = on_close;
  UINavigationController *navigation =
      [[UINavigationController alloc] initWithRootViewController:settings];
  navigation.modalPresentationStyle = UIModalPresentationFormSheet;
  // Closing by swipe would skip onClose and leave the game paused.
  navigation.modalInPresentation = YES;
  return navigation;
}

// ---------------------------------------------------------------------------
// Touch controls
// ---------------------------------------------------------------------------

struct TouchButton {
  Control control;
  NSString *label;
  CGPoint center;
  CGFloat radius;
  CAShapeLayer *shape;
  CATextLayer *text;
  UITouch *touch;
};

static bool Unused(const TouchButton &button) {
  return button.control == Control::Y || button.control == Control::L ||
         button.control == Control::R;
}

@interface TouchControls : UIView
@end

@implementation TouchControls {
  std::array<TouchButton, 8> _buttons;
  CAShapeLayer *_stickBase;
  CAShapeLayer *_stickKnob;
  UITouch *_stickTouch;
  CGPoint _stickHome;
  CGPoint _stickCenter;
  UIImpactFeedbackGenerator *_haptics;
}

static constexpr CGFloat kStickRadius = 58;

- (instancetype)initWithFrame:(CGRect)frame {
  self = [super initWithFrame:frame];
  self.multipleTouchEnabled = YES;
  self.isAccessibilityElement = NO;
  _haptics = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
  _buttons = {{{Control::A, T(@"JUMP", @"SPRUNG"), {}, 36},
               {Control::B, @"BOOST", {}, 30},
               {Control::X, T(@"SLIDE", @"DUCKEN"), {}, 30},
               {Control::Z, @"WISP", {}, 28},
               {Control::Y, @"Y", {}, 24},
               {Control::L, @"L", {}, 24},
               {Control::R, @"R", {}, 24},
               {Control::Start, @"START", {}, 22}}};
  for (TouchButton &button : _buttons) {
    button.shape = [self circle:button.radius];
    button.text = [CATextLayer layer];
    const CGFloat size = button.label.length > 1 ? 11 : 20;
    button.text.string = button.label;
    button.text.font = (__bridge CFTypeRef)[UIFont boldSystemFontOfSize:size];
    button.text.fontSize = size;
    button.text.alignmentMode = kCAAlignmentCenter;
    button.text.foregroundColor = UIColor.whiteColor.CGColor;
    button.text.bounds = CGRectMake(0, 0, button.radius * 2, size * 1.25);
    [button.shape addSublayer:button.text];
  }
  _stickBase = [self circle:kStickRadius];
  _stickKnob = [self circle:26];
  return self;
}

- (CAShapeLayer *)circle:(CGFloat)radius {
  CAShapeLayer *layer = [CAShapeLayer layer];
  layer.path = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(-radius, -radius, radius * 2,
                                                                 radius * 2)].CGPath;
  layer.fillColor = [UIColor colorWithWhite:0 alpha:0.45].CGColor;
  layer.strokeColor = [UIColor colorWithWhite:1 alpha:0.8].CGColor;
  layer.lineWidth = 1.5;
  [self.layer addSublayer:layer];
  return layer;
}

- (void)didMoveToWindow {
  [super didMoveToWindow];
  const CGFloat scale = self.traitCollection.displayScale ?: 3;
  for (TouchButton &button : _buttons)
    button.text.contentsScale = scale;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  const CGRect area = UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets);
  const CGFloat right = CGRectGetMaxX(area) - 12;
  const CGFloat bottom = CGRectGetMaxY(area) - 14;
  const CGFloat top = CGRectGetMinY(area) + 14;
  const CGFloat scale = g_touch.scale;
  const CATransform3D size = CATransform3DMakeScale(scale, scale, 1);
  const CGPoint pad = CGPointMake(right - 82 * scale, bottom - 88 * scale);

  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  const std::array<CGPoint, 8> centers{{
      {pad.x, pad.y + 50 * scale},                    // A: jump, the thumb's resting place
      {pad.x - 60 * scale, pad.y - 4 * scale},        // B: boost
      {pad.x + 56 * scale, pad.y - 4 * scale},        // X: crouch
      {pad.x, pad.y - 58 * scale},                    // Z: Wisp
      // Below the game's own displays, which sit in the upper corners.
      {right - 98 * scale, top + 136},                // Y
      {CGRectGetMinX(area) + 40, top + 136},          // L
      {right - 28 * scale, top + 136},                // R
      {CGRectGetMidX(area) + 64, CGRectGetMinY(area) + 24} // Start, beside the menu
  }};
  for (size_t i = 0; i < _buttons.size(); ++i) {
    TouchButton &button = _buttons[i];
    button.center = centers[i];
    button.shape.position = button.center;
    button.shape.hidden = Unused(button) && !g_touch.all;
    button.shape.transform = size;
    button.text.position = CGPointZero;
  }
  _stickHome = CGPointMake(CGRectGetMinX(area) + 92 * scale, bottom - 74 * scale);
  _stickBase.transform = _stickKnob.transform = size;
  if (!_stickTouch)
    [self moveStickTo:_stickHome knob:_stickHome];
  [CATransaction commit];
}

- (void)moveStickTo:(CGPoint)center knob:(CGPoint)knob {
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  _stickCenter = center;
  _stickBase.position = center;
  _stickKnob.position = knob;
  [CATransaction commit];
}

- (void)updateStick:(CGPoint)point {
  CGFloat dx = point.x - _stickCenter.x;
  CGFloat dy = point.y - _stickCenter.y;
  const CGFloat distance = hypot(dx, dy);
  const CGFloat radius = kStickRadius * g_touch.scale;
  if (distance > radius) {
    dx *= radius / distance;
    dy *= radius / distance;
  }
  [self moveStickTo:_stickCenter
               knob:CGPointMake(_stickCenter.x + dx, _stickCenter.y + dy)];
  host::SetControl(Control::StickX, dx / radius);
  host::SetControl(Control::StickY, -dy / radius);
}

- (void)set:(TouchButton &)button touch:(UITouch *)touch {
  button.touch = touch;
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  button.shape.fillColor =
      [UIColor colorWithWhite:touch ? 1 : 0 alpha:touch ? 0.6 : 0.45].CGColor;
  [CATransaction commit];
  if (touch) {
    host::SetControl(button.control, 1);
    if (g_touch.haptics)
      [_haptics impactOccurred];
  } else {
    host::ReleaseControl(button.control);
  }
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for (UITouch *touch in touches) {
    const CGPoint point = [touch locationInView:self];
    TouchButton *hit = nullptr;
    CGFloat nearest = 0;
    for (TouchButton &button : _buttons) {
      // Fingers land beside small targets, so accept a margin around them.
      const CGFloat distance = hypot(point.x - button.center.x, point.y - button.center.y);
      if (distance < button.radius * g_touch.scale + 16 && !button.touch && !button.shape.hidden &&
          (!hit || distance < nearest)) {
        hit = &button;
        nearest = distance;
      }
    }
    if (hit) {
      [self set:*hit touch:touch];
    } else if (!_stickTouch && point.x < CGRectGetMidX(self.bounds)) {
      // The stick appears wherever the left thumb goes down.
      _stickTouch = touch;
      [self moveStickTo:point knob:point];
      [self updateStick:point];
    }
  }
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  if (_stickTouch && [touches containsObject:_stickTouch])
    [self updateStick:[_stickTouch locationInView:self]];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for (UITouch *touch in touches) {
    for (TouchButton &button : _buttons)
      if (button.touch == touch)
        [self set:button touch:nil];
    if (touch == _stickTouch)
      [self releaseStick];
  }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  [self touchesEnded:touches withEvent:event];
}

- (void)releaseStick {
  _stickTouch = nil;
  [self moveStickTo:_stickHome knob:_stickHome];
  host::ReleaseControl(Control::StickX);
  host::ReleaseControl(Control::StickY);
}

- (void)releaseAll {
  for (TouchButton &button : _buttons)
    if (button.touch)
      [self set:button touch:nil];
  [self releaseStick];
}
@end

// ---------------------------------------------------------------------------
// Game screen
// ---------------------------------------------------------------------------

@interface GameView : UIView
@end

@implementation GameView
+ (Class)layerClass {
  return CAMetalLayer.class;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  self.layer.contentsScale = self.window.screen.nativeScale ?: UIScreen.mainScreen.nativeScale;
  host::SurfaceResized();
}
@end

@interface GameController : UIViewController
@end

@implementation GameController {
  TouchControls *_controls;
  UIButton *_menu;
  BOOL _menuOpen;
  CADisplayLink *_steadyDisplay;
}

- (void)keepDisplaySteady {
}

- (void)loadView {
  self.view = [GameView new];
  self.view.backgroundColor = UIColor.blackColor;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  _controls = [[TouchControls alloc] initWithFrame:self.view.bounds];
  _controls.autoresizingMask =
      UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  [self.view addSubview:_controls];

  __weak GameController *weak = self;
  UIButtonConfiguration *style = [UIButtonConfiguration plainButtonConfiguration];
  style.image = [UIImage systemImageNamed:@"gearshape.fill"];
  style.baseForegroundColor = UIColor.whiteColor;
  _menu = [UIButton buttonWithConfiguration:style
                              primaryAction:[UIAction actionWithHandler:^(UIAction *) {
                                [weak openMenu];
                              }]];
  _menu.accessibilityLabel = T(@"Settings", @"Einstellungen");
  _menu.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_menu];
  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [_menu.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
    [_menu.topAnchor constraintEqualToAnchor:safe.topAnchor],
    [_menu.widthAnchor constraintGreaterThanOrEqualToConstant:44],
    [_menu.heightAnchor constraintGreaterThanOrEqualToConstant:44],
  ]];

  NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
  for (NSString *name in @[ GCControllerDidConnectNotification,
                            GCControllerDidDisconnectNotification ])
    [center addObserver:self selector:@selector(refreshControls) name:name object:nil];
  [center addObserver:self
             selector:@selector(willResignActive)
                 name:UIApplicationWillResignActiveNotification
               object:nil];
  [center addObserver:self
             selector:@selector(didBecomeActive)
                 name:UIApplicationDidBecomeActiveNotification
               object:nil];
  [self refreshControls];
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  if (!g_runtime)
    [self startGame];
}

- (void)refreshControls {
  // A connected controller replaces the touch controls.
  _controls.hidden = GCController.controllers.count > 0 && !g_touch.always;
  _controls.alpha = g_touch.opacity;
  [_controls setNeedsLayout];
  _menu.alpha = g_touch.opacity;
}

- (void)startGame {
  // Without this, screens with a variable rate drop to 48 Hz for a moment every now and then.
  _steadyDisplay = [CADisplayLink displayLinkWithTarget:self selector:@selector(keepDisplaySteady)];
  _steadyDisplay.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
  [_steadyDisplay addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];

  UIApplication.sharedApplication.idleTimerDisabled = YES;
  host::SetMetalLayer((__bridge void *)self.view.layer);
  NSArray<NSString *> *arguments = NSProcessInfo.processInfo.arguments;
  host::SetLogPerformance([arguments containsObject:@"--log-performance"],
                          DocumentsPath("frames.csv").c_str());
  host::SetThermalState(static_cast<int>(NSProcessInfo.processInfo.thermalState));
  const CGSize screen = UIScreen.mainScreen.nativeBounds.size;
  host::SetScreenPixels(screen.width * screen.height);
  [NSNotificationCenter.defaultCenter
      addObserverForName:NSProcessInfoThermalStateDidChangeNotification
                  object:nil
                   queue:NSOperationQueue.mainQueue
              usingBlock:^(NSNotification *) {
                host::SetThermalState(static_cast<int>(NSProcessInfo.processInfo.thermalState));
              }];

  moderngekko::RuntimeConfig config;
  config.game_root = DocumentsPath("game");
  config.user_directory = DocumentsPath("user");
  // A module built with COLORS_CPK_HLE reads the game's archive itself and is
  // told where to find it this way.
  setenv("COLORS_GAME_ROOT", config.game_root.c_str(), 1);
  config.module = moderngekko::ModuleSource::DynamicPath(
      std::filesystem::path(NSBundle.mainBundle.privateFrameworksPath.fileSystemRepresentation) /
      "gSNCE8P_recomp.dylib");
  config.graphics = MakeGraphicsSettings();
  config.tuning = g_settings.tuning;
  config.fullscreen = true;
  config.enable_60fps = g_settings.enable_60fps;
  config.show_stats = g_settings.show_stats;
  config.show_fps_in_title = false;
  config.window_title = "Sonic Colors";

  // For measuring one scene repeatedly: --load-state FILE, relative to Documents.
  const NSUInteger state = [arguments indexOfObject:@"--load-state"];
  if (state != NSNotFound && state + 1 < arguments.count)
    config.load_state_path = DocumentsPath(arguments[state + 1].UTF8String);

  // For tests without touching the device: --press SECOND:CONTROL[:HOLD],... where
  // CONTROL is A, B, X, Y, START, UP (stick forward) or RIGHT (stick right).
  const NSUInteger press = [arguments indexOfObject:@"--press"];
  if (press != NSNotFound && press + 1 < arguments.count) {
    NSDictionary<NSString *, NSNumber *> *names = @{
      @"A" : @(int(host::Control::A)), @"B" : @(int(host::Control::B)),
      @"X" : @(int(host::Control::X)), @"Y" : @(int(host::Control::Y)),
      @"START" : @(int(host::Control::Start)), @"UP" : @(int(host::Control::StickY)),
      @"RIGHT" : @(int(host::Control::StickX))
    };
    for (NSString *entry in [arguments[press + 1] componentsSeparatedByString:@","]) {
      NSArray<NSString *> *parts = [entry componentsSeparatedByString:@":"];
      NSNumber *name = parts.count > 1 ? names[parts[1]] : nil;
      if (!name)
        continue;
      const auto control = static_cast<host::Control>(name.intValue);
      const double start = parts[0].doubleValue;
      const double hold = parts.count > 2 ? parts[2].doubleValue : 0.3;
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(start * NSEC_PER_SEC)),
                     dispatch_get_main_queue(), ^{ host::SetControl(control, 1); });
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t((start + hold) * NSEC_PER_SEC)),
                     dispatch_get_main_queue(), ^{ host::ReleaseControl(control); });
    }
  }

  // For measuring what a change of settings costs: --change SECOND:KEY=VALUE[;KEY=VALUE],...
  const NSUInteger change = [arguments indexOfObject:@"--change"];
  if (change != NSNotFound && change + 1 < arguments.count) {
    for (NSString *entry in [arguments[change + 1] componentsSeparatedByString:@","]) {
      const NSRange colon = [entry rangeOfString:@":"];
      const double start = entry.doubleValue;
      if (colon.location == NSNotFound || start <= 0)
        continue;
      NSArray<NSString *> *lines =
          [[entry substringFromIndex:colon.location + 1] componentsSeparatedByString:@";"];
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(start * NSEC_PER_SEC)),
                     dispatch_get_main_queue(), ^{
        host::SetPaused(true, false);
        ChangeSettingsForTest(lines);
        std::fprintf(stderr, "[test] changed %s\n", entry.UTF8String);
      });
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t((start + 0.7) * NSEC_PER_SEC)),
                     dispatch_get_main_queue(), ^{ host::SetPaused(false, false); });
    }
  }

  // Dolphin's host thread. UIKit keeps the main thread to itself.
  __weak GameController *weak = self;
  std::thread([weak, config = std::move(config)]() mutable {
    moderngekko::RuntimeCreateResult created =
        moderngekko::Runtime::Create(std::move(config));
    std::optional<moderngekko::RuntimeError> error = std::move(created.error);
    if (created.runtime) {
      moderngekko::Runtime *runtime = created.runtime.release();
      dispatch_sync(dispatch_get_main_queue(), ^{ g_runtime.reset(runtime); });
      error = runtime->Run().error;
    }
    NSString *message = error ? @(error->message.c_str())
                              : T(@"The game has ended.", @"Das Spiel wurde beendet.");
    NSLog(@"game stopped: %@", message);
    dispatch_async(dispatch_get_main_queue(), ^{ [weak showStopped:message]; });
  }).detach();
}

- (void)showStopped:(NSString *)message {
  UIAlertController *alert =
      [UIAlertController alertControllerWithTitle:@"Sonic Colors"
                                          message:message
                                   preferredStyle:UIAlertControllerStyleAlert];
  // The runtime keeps process-wide state, so a new game needs a new process.
  [alert addAction:[UIAlertAction actionWithTitle:T(@"Close app", @"App schließen")
                                            style:UIAlertActionStyleDefault
                                          handler:^(UIAlertAction *) { exit(0); }]];
  [self presentViewController:alert animated:YES completion:nil];
}

- (void)openMenu {
  if (_menuOpen)
    return;
  _menuOpen = YES;
  [_controls releaseAll];
  host::SetPaused(true, false);
  __weak GameController *weak = self;
  [self presentViewController:MakeSettings(^{ [weak closeMenu]; }) animated:YES completion:nil];
}

- (void)closeMenu {
  _menuOpen = NO;
  [self refreshControls];
  host::SetPaused(false, false);
}

- (void)willResignActive {
  // iOS ends apps that use the GPU in the background, so wait for the pause.
  [_controls releaseAll];
  host::SetPaused(true, true);
}

- (void)didBecomeActive {
  if (!_menuOpen)
    host::SetPaused(false, false);
}

- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
  return UIInterfaceOrientationMaskLandscape;
}
@end

// ---------------------------------------------------------------------------
// Start screen
// ---------------------------------------------------------------------------

@interface StartController : UIViewController
@end

@implementation StartController {
  UILabel *_status;
  UIButton *_play;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorWithRed:0.03 green:0.07 blue:0.2 alpha:1];

  UILabel *title = [UILabel new];
  title.text = @"Sonic Colors";
  title.font = [UIFont systemFontOfSize:44 weight:UIFontWeightHeavy];
  title.textColor = UIColor.whiteColor;

  _status = [UILabel new];
  _status.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
  _status.textColor = [UIColor colorWithWhite:1 alpha:0.75];
  _status.numberOfLines = 0;
  _status.textAlignment = NSTextAlignmentCenter;

  __weak StartController *weak = self;
  UIButtonConfiguration *filled = [UIButtonConfiguration filledButtonConfiguration];
  filled.title = T(@"Play", @"Spielen");
  filled.buttonSize = UIButtonConfigurationSizeLarge;
  filled.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
  _play = [UIButton buttonWithConfiguration:filled
                              primaryAction:[UIAction actionWithHandler:^(UIAction *) {
                                [weak play];
                              }]];
  UIButtonConfiguration *tinted = [UIButtonConfiguration tintedButtonConfiguration];
  tinted.title = T(@"Settings", @"Einstellungen");
  tinted.buttonSize = UIButtonConfigurationSizeLarge;
  tinted.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
  UIButton *settings =
      [UIButton buttonWithConfiguration:tinted
                          primaryAction:[UIAction actionWithHandler:^(UIAction *) {
                            [weak presentViewController:MakeSettings(nil)
                                               animated:YES
                                             completion:nil];
                          }]];

  UIStackView *buttons = [[UIStackView alloc] initWithArrangedSubviews:@[ _play, settings ]];
  buttons.spacing = 16;
  UIStackView *stack =
      [[UIStackView alloc] initWithArrangedSubviews:@[ title, _status, buttons ]];
  stack.axis = UILayoutConstraintAxisVertical;
  stack.alignment = UIStackViewAlignmentCenter;
  stack.spacing = 20;
  stack.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:stack];
  UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [stack.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
    [stack.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
    [stack.widthAnchor constraintLessThanOrEqualToAnchor:safe.widthAnchor constant:-32],
  ]];
  [NSNotificationCenter.defaultCenter addObserver:self
                                         selector:@selector(refresh)
                                             name:UIApplicationDidBecomeActiveNotification
                                           object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];
  [self refresh];
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  // Lets a test start the game without a tap.
  if ([NSProcessInfo.processInfo.arguments containsObject:@"--play"] && _play.enabled)
    [self play];
}

- (void)refresh {
  const auto inspected = moderngekko::InspectGame(DocumentsPath("game"));
  const bool ready = inspected && inspected.metadata->disc_id == "SNCE8P";
  _play.enabled = ready;
  if (ready)
    _status.text = GCController.controllers.count
                       ? T(@"Ready. Controller connected.", @"Bereit. Controller verbunden.")
                       : T(@"Ready.", @"Bereit.");
  else if (inspected)
    _status.text = T(@"This is a different disc. The app needs the US version (SNCE8P).",
                     @"Das ist eine andere Disc. Die App braucht die US-Version (SNCE8P).");
  else
    _status.text =
        T(@"Game data is missing. Copy your extracted disc (the folders sys and files) to "
          @"On My iPhone > Sonic Colors > game.",
          @"Spieldaten fehlen. Kopiere deine entpackte Disc (Ordner sys und files) nach "
          @"Auf meinem iPhone > Sonic Colors > game.");
}

- (void)play {
  _play.enabled = NO;
  self.view.window.rootViewController = [GameController new];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
  return UIInterfaceOrientationMaskLandscape;
}
@end

// ---------------------------------------------------------------------------
// Application
// ---------------------------------------------------------------------------

@interface SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation SceneDelegate
- (void)scene:(UIScene *)scene
    willConnectToSession:(UISceneSession *)session
                 options:(UISceneConnectionOptions *)options {
  self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
  self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  self.window.rootViewController = [StartController new];
  [self.window makeKeyAndVisible];
}
@end

@interface AppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation AppDelegate
- (BOOL)application:(UIApplication *)application
    didFinishLaunchingWithOptions:(NSDictionary *)options {
  SDL_SetMainReady(); // SDL reads the controllers; UIKit owns main().
  LoadSettings();

  // The silent switch mutes the game, as with other games.
  AVAudioSession *session = AVAudioSession.sharedInstance;
  [session setCategory:AVAudioSessionCategorySoloAmbient error:nil];
  [session setActive:YES error:nil];

  // Four gigabytes that can be copied again do not belong in a backup.
  std::error_code ec;
  std::filesystem::create_directories(DocumentsPath("game"), ec);
  NSURL *game = [NSURL fileURLWithPath:@(DocumentsPath("game").c_str())];
  [game setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
  return YES;
}
@end

int main(int argc, char **argv) {
  @autoreleasepool {
    // Without a debugger attached stderr is lost; keep the last run's log.
    if (!isatty(STDERR_FILENO))
      freopen(DocumentsPath("log.txt").c_str(), "w", stderr);
    setvbuf(stderr, nullptr, _IOLBF, 0);
    return UIApplicationMain(argc, argv, nil, NSStringFromClass(AppDelegate.class));
  }
}
