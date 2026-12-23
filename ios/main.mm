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

#include <array>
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
static float g_touch_opacity = 0.45f;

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
  if ([defaults objectForKey:@"touchOpacity"])
    g_touch_opacity = [defaults floatForKey:@"touchOpacity"];
}

static void SaveSettings() {
  std::string error;
  if (!fe::SaveConfig(DocumentsPath("user"), g_settings, &error))
    NSLog(@"could not save settings: %s", error.c_str());
  [NSUserDefaults.standardUserDefaults setFloat:g_touch_opacity forKey:@"touchOpacity"];
  if (g_runtime)
    g_runtime->UpdateGraphics(MakeGraphicsSettings(), g_settings.show_stats);
}

// ---------------------------------------------------------------------------
// Settings screen
// ---------------------------------------------------------------------------

@interface SettingsController : UITableViewController
@property(nonatomic, copy) void (^onClose)(void);
@end

@implementation SettingsController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = T(@"Settings", @"Einstellungen");
  __weak SettingsController *weak = self;
  self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                    primaryAction:[UIAction actionWithHandler:^(UIAction *) {
             SettingsController *strong = weak;
             [strong dismissViewControllerAnimated:YES completion:strong.onClose];
           }]];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)table { return 3; }

- (NSInteger)tableView:(UITableView *)table numberOfRowsInSection:(NSInteger)section {
  return std::array<NSInteger, 3>{5, 2, 2}[section];
}

- (NSString *)tableView:(UITableView *)table titleForHeaderInSection:(NSInteger)section {
  return @[ T(@"Picture", @"Bild"), T(@"Performance", @"Leistung"),
            T(@"Extras", @"Extras") ][section];
}

- (NSString *)tableView:(UITableView *)table titleForFooterInSection:(NSInteger)section {
  if (section == 0)
    return T(@"Fill shows more of the level instead of stretching the picture.",
             @"Füllen zeigt mehr vom Level, statt das Bild zu verzerren.");
  if (section == 1)
    return T(@"The frame rate changes the next time the game starts.",
             @"Die Bildrate ändert sich beim nächsten Start des Spiels.");
  return T(@"Texture packs go into user/Load/Textures/SNCE8P in this app's folder.",
           @"Texturpakete gehören im App-Ordner nach user/Load/Textures/SNCE8P.");
}

- (UISegmentedControl *)segments:(NSArray<NSString *> *)titles
                        selected:(NSInteger)selected
                          change:(void (^)(NSInteger))change {
  __weak SettingsController *weak = self;
  UISegmentedControl *control = [[UISegmentedControl alloc] initWithItems:titles];
  control.selectedSegmentIndex = selected;
  [control addAction:[UIAction actionWithHandler:^(UIAction *action) {
             change(((UISegmentedControl *)action.sender).selectedSegmentIndex);
             SaveSettings();
             // The profile row reflects the individual values and vice versa.
             [weak.tableView reloadData];
           }]
      forControlEvents:UIControlEventValueChanged];
  return control;
}

- (UISwitch *)toggle:(BOOL)on change:(void (^)(BOOL))change {
  UISwitch *control = [UISwitch new];
  control.on = on;
  [control addAction:[UIAction actionWithHandler:^(UIAction *action) {
             change(((UISwitch *)action.sender).on);
             SaveSettings();
           }]
      forControlEvents:UIControlEventValueChanged];
  return control;
}

// Position of the current value in a list of choices, or no selection.
template <typename Value, size_t N>
static NSInteger IndexOf(const std::array<Value, N> &choices, const Value &value) {
  for (size_t i = 0; i < N; ++i)
    if (choices[i] == value)
      return i;
  return UISegmentedControlNoSegment;
}

- (UITableViewCell *)tableView:(UITableView *)table
         cellForRowAtIndexPath:(NSIndexPath *)path {
  static const std::array<float, 5> scales{0.5f, 0.75f, 1.0f, 1.5f, 2.0f};
  static const std::array<std::string, 3> shapes{"Fill", "16:9", "4:3"};
  static const std::array<std::string, 3> smoothing{"None", "MSAAx2", "MSAAx4"};
  static const std::array<int, 4> filtering{1, 4, 8, 16};

  NSString *title = nil;
  UIView *control = nil;
  switch (path.section * 10 + path.row) {
  case 0:
    title = T(@"Profile", @"Profil");
    control = [self segments:@[ T(@"Battery", @"Akku"), T(@"Balanced", @"Ausgewogen"),
                                T(@"Quality", @"Qualität") ]
                    selected:CurrentProfile()
                      change:^(NSInteger i) { ApplyProfile((int)i); }];
    break;
  case 1:
    title = T(@"Resolution", @"Auflösung");
    control = [self segments:@[ @"50 %", @"75 %", @"100 %", @"150 %", @"200 %" ]
                    selected:IndexOf(scales, g_settings.resolution_scale)
                      change:^(NSInteger i) { g_settings.resolution_scale = scales[i]; }];
    break;
  case 2:
    title = T(@"Picture shape", @"Bildformat");
    control = [self segments:@[ T(@"Fill", @"Füllen"), @"16:9", @"4:3" ]
                    selected:IndexOf(shapes, g_settings.aspect_ratio)
                      change:^(NSInteger i) { g_settings.aspect_ratio = shapes[i]; }];
    break;
  case 3:
    title = T(@"Edge smoothing", @"Kantenglättung");
    control = [self segments:@[ T(@"Off", @"Aus"), @"2x", @"4x" ]
                    selected:IndexOf(smoothing, g_settings.anti_aliasing)
                      change:^(NSInteger i) { g_settings.anti_aliasing = smoothing[i]; }];
    break;
  case 4:
    title = T(@"Texture filtering", @"Texturfilter");
    control = [self segments:@[ @"1x", @"4x", @"8x", @"16x" ]
                    selected:IndexOf(filtering, g_settings.anisotropic_filtering)
                      change:^(NSInteger i) {
                        g_settings.anisotropic_filtering = filtering[i];
                      }];
    break;
  case 10:
    title = T(@"60 frames per second", @"60 Bilder pro Sekunde");
    control = [self toggle:g_settings.enable_60fps
                    change:^(BOOL on) { g_settings.enable_60fps = on; }];
    break;
  case 11:
    title = T(@"Show speed", @"Leistung anzeigen");
    control = [self toggle:g_settings.show_stats
                    change:^(BOOL on) { g_settings.show_stats = on; }];
    break;
  case 20:
    title = T(@"HD textures", @"HD-Texturen");
    control = [self toggle:g_settings.custom_textures
                    change:^(BOOL on) { g_settings.custom_textures = on; }];
    break;
  case 21: {
    title = T(@"Touch controls", @"Touch-Tasten");
    UISlider *slider = [[UISlider alloc] initWithFrame:CGRectMake(0, 0, 220, 30)];
    slider.minimumValue = 0.1f;
    slider.value = g_touch_opacity;
    slider.continuous = NO;
    [slider addAction:[UIAction actionWithHandler:^(UIAction *action) {
              g_touch_opacity = ((UISlider *)action.sender).value;
              SaveSettings();
            }]
        forControlEvents:UIControlEventValueChanged];
    control = slider;
    break;
  }
  }

  UITableViewCell *cell =
      [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:nil];
  cell.textLabel.text = title;
  cell.accessoryView = control;
  cell.selectionStyle = UITableViewCellSelectionStyleNone;
  return cell;
}
@end

static UINavigationController *MakeSettings(void (^on_close)(void)) {
  SettingsController *settings =
      [[SettingsController alloc] initWithStyle:UITableViewStyleInsetGrouped];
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
  _buttons = {{{Control::A, @"A", {}, 36},
               {Control::B, @"B", {}, 28},
               {Control::X, @"X", {}, 28},
               {Control::Y, @"Y", {}, 28},
               {Control::L, @"L", {}, 28},
               {Control::R, @"R", {}, 28},
               {Control::Z, @"Z", {}, 24},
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
  const CGPoint pad = CGPointMake(right - 82, bottom - 88);

  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  const std::array<CGPoint, 8> centers{{
      {pad.x, pad.y + 50},                    // A: jump, the thumb's resting place
      {pad.x + 56, pad.y - 4},                // B
      {pad.x - 60, pad.y - 4},                // X
      {pad.x, pad.y - 54},                    // Y
      // Below the game's own displays, which sit in the upper corners.
      {CGRectGetMinX(area) + 40, top + 136},  // L
      {right - 28, top + 136},                // R
      {right - 98, top + 136},                // Z
      {CGRectGetMidX(area) + 64, CGRectGetMinY(area) + 24} // Start, beside the menu
  }};
  for (size_t i = 0; i < _buttons.size(); ++i) {
    TouchButton &button = _buttons[i];
    button.center = centers[i];
    button.shape.position = button.center;
    button.text.position = CGPointZero;
  }
  _stickHome = CGPointMake(CGRectGetMinX(area) + 92, bottom - 74);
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
  if (distance > kStickRadius) {
    dx *= kStickRadius / distance;
    dy *= kStickRadius / distance;
  }
  [self moveStickTo:_stickCenter
               knob:CGPointMake(_stickCenter.x + dx, _stickCenter.y + dy)];
  host::SetControl(Control::StickX, dx / kStickRadius);
  host::SetControl(Control::StickY, -dy / kStickRadius);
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
      if (distance < button.radius + 16 && !button.touch && (!hit || distance < nearest)) {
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
  _controls.hidden = GCController.controllers.count > 0;
  _controls.alpha = g_touch_opacity;
  _menu.alpha = g_touch_opacity;
}

- (void)startGame {
  UIApplication.sharedApplication.idleTimerDisabled = YES;
  host::SetMetalLayer((__bridge void *)self.view.layer);
  NSArray<NSString *> *arguments = NSProcessInfo.processInfo.arguments;
  host::SetLogPerformance([arguments containsObject:@"--log-performance"]);
  host::SetThermalState(static_cast<int>(NSProcessInfo.processInfo.thermalState));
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
