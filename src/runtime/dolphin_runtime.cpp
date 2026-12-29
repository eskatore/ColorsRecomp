#include "moderngekko/runtime.hpp"

#include "AudioCommon/AudioCommon.h"
#include "Common/Config/Config.h"
#include "Common/DynamicLibrary.h"
#include "Common/HookableEvent.h"
#include "Common/StringUtil.h"
#include "Core/Boot/Boot.h"
#include "Core/Boot/BootManager.h"
#include "Core/Config/GraphicsSettings.h"
#include "Core/Config/MainSettings.h"
#include "Core/Config/StaticRecompSettings.h"
#include "Core/Config/WiimoteSettings.h"
#include "Core/Core.h"
#include "Core/HW/GBACore.h"
#include "Core/HW/GCPad.h"
#include "Core/HW/GCPadEmu.h"
#include "Core/HW/Memmap.h"
#include "Core/HW/SI/SI.h"
#include "Core/HW/SI/SI_Device.h"
#include "Core/HW/Wiimote.h"
#include "Core/Host.h"
#include "Core/NetPlay/NetPlayClient.h"
#include "Core/PowerPC/JitInterface.h"
#include "Core/PowerPC/MMU.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/State.h"
#include "Core/System.h"
#include "DolphinNoGUI/Platform.h"
#include "InputCommon/ControllerEmu/Control/Control.h"
#include "InputCommon/ControllerEmu/ControlGroup/ControlGroup.h"
#include "InputCommon/ControllerEmu/Setting/NumericSetting.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/ControllerInterface/CoreDevice.h"
#include "InputCommon/ControllerInterface/Touch/InputOverrider.h"
#include "InputCommon/InputConfig.h"
#include "UICommon/UICommon.h"
#include "VideoCommon/AdaptiveResolution.h"
#include "VideoCommon/FramePacing.h"
#include "VideoCommon/FrameDumper.h"
#include "VideoCommon/PerformanceMetrics.h"
#include "VideoCommon/PostProcessing.h"
#include "VideoCommon/Present.h"
#include "VideoCommon/VideoEvents.h"
#include "VideoCommon/VideoConfig.h"
#include "../module/cheats.h"
#include "automation_protocol.hpp"
#include "dolphin_runtime_internal.hpp"
#ifdef MODERNGEKKO_IOS
#include "ios_host.hpp"
#endif
#include "moderngekko/cpu_state.h"
#include "moderngekko/mod_loader.hpp"
#include "moderngekko/module_loader.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <fmt/format.h>
#include <mutex>
#include <set>
#include <span>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
std::mutex s_runtime_mutex;
bool s_runtime_active = false;
Platform *s_platform = nullptr;
std::string s_window_title;
bool s_show_fps_in_title = true;
bool s_external_ui_common = false;
std::unique_ptr<BootSessionData> s_boot_session_data;

struct AntiAliasingSelection {
  unsigned int samples = 1;
  bool supersampling = false;
};

// The frontend stores canonical "None"/"MSAAxN"/"SSAAxN" strings, but accept
// lowercase as well for direct RuntimeConfig users.
AntiAliasingSelection ParseAntiAliasingSelection(std::string_view value) {
  AntiAliasingSelection selection;
  std::string lower(value);
  std::ranges::transform(lower, lower.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });

  bool supersampling = false;
  if (lower.starts_with("msaa")) {
    // Multisampling.
  } else if (lower.starts_with("ssaa")) {
    supersampling = true;
  } else {
    return selection;
  }

  std::string_view suffix(lower);
  suffix.remove_prefix(4);
  if (!suffix.empty() && suffix.front() == 'x')
    suffix.remove_prefix(1);
  unsigned int samples = 0;
  const auto parsed =
      std::from_chars(suffix.data(), suffix.data() + suffix.size(), samples);
  if (suffix.empty() || parsed.ec != std::errc{} ||
      parsed.ptr != suffix.data() + suffix.size() ||
      (samples != 2 && samples != 4 && samples != 8)) {
    return selection;
  }

  selection.samples = samples;
  selection.supersampling = supersampling;
  return selection;
}

std::string FormatWindowTitle(const std::string &title, double fps) {
  if (!std::isfinite(fps) || fps < 0.0)
    fps = 0.0;
  return fmt::format("{} | {:.1f} FPS", title, fps);
}

PowerPC::CPUCore SelectCPUCore() {
  static const bool static_recomp = [] {
    const char *v = std::getenv("MODERNGEKKO_STATICRECOMP");
    return !v || !*v || *v != '0';
  }();
  if (static_recomp)
    return PowerPC::CPUCore::StaticRecomp;
#ifdef _M_ARM_64
  return PowerPC::CPUCore::JITARM64;
#else
  return PowerPC::CPUCore::JIT64;
#endif
}

// Static-recomp idle-loop skipping.
//
// A recompiled game runs its own OS scheduler, so when every guest thread is
// blocked (typically waiting for the next VI field or decrementer tick) the
// CPU sits in the kernel's idle thread spinning on __OSReschedule.  Emulating
// that spin consumes the whole host core for no guest progress: the runtime
// reaches the frame deadline by brute force instead of letting CoreTiming fast
// forward to the next scheduled event.  Pointing the chassis at the idle
// loop's post-reschedule PC turns those spins into CoreTiming::Idle() skips.
//
// The value is per-title (it names an address in the game image).  Sonic
// Colors is the in-tree target; other titles can set COLORS_IDLE_PC (hex or
// decimal, 0 disables) without a rebuild.
u32 DefaultIdlePcForGame(const std::string &game_id) {
  if (game_id == "SNCE8P")
    return 0x803EBF50u;
  return 0;
}

// Sonic Colors caps its frame loop at 30 Hz.  The published Action Replay code
// that lifts the cap is two byte writes:
//   008F2D97 00000001
//   0090DB0B 00000001
// The first address lies in the loaded game image; the second is past the
// image's BSS, inside runtime heap state.  That is why the code has to be
// applied again on every VI field instead of once at boot.
constexpr u32 COLORS_60FPS_WRITES[] = {0x808F2D97u, 0x8090DB0Bu};

bool EnvBoolean(const char *name, bool fallback) {
  const char *raw = std::getenv(name);
  if (!raw || !*raw)
    return fallback;
  std::string value(raw);
  std::ranges::transform(value, value.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  if (value == "0" || value == "false" || value == "no" || value == "off")
    return false;
  if (value == "1" || value == "true" || value == "yes" || value == "on")
    return true;
  return fallback;
}

// The config.ini value is the normal way to toggle the patch; COLORS_60FPS
// overrides it for scripts (the runner maps --60fps/--no-60fps onto it).
bool Colors60FpsEnabled(bool configured) {
  return EnvBoolean("COLORS_60FPS", configured);
}

u32 ResolveIdlePc(const std::string &game_id) {
  const char *env = std::getenv("COLORS_IDLE_PC");
  if (env && *env) {
    char *end = nullptr;
    const unsigned long parsed = std::strtoul(env, &end, 0);
    return end != env ? static_cast<u32>(parsed) : 0;
  }

  // Keep the diagnostics faithful: a trace or lockstep replay observes the
  // per-dispatch / per-block schedule, which idle skipping would change.
  if (const char *trace = std::getenv("STATICRECOMP_TRACE_FILE");
      trace && *trace)
    return 0;
  if (std::getenv("STATICRECOMP_DISPATCH_SAMPLES"))
    return 0;
  if (const char *lockstep = std::getenv("STATICRECOMP_LOCKSTEP");
      lockstep && lockstep[0] != '0' && lockstep[0] != '\0')
    return 0;

  const u32 idle_pc = DefaultIdlePcForGame(game_id);
  if (idle_pc != 0) {
    // The module's batched dispatcher stops a batch at the same PC so the
    // chassis sees it and performs the skip.  Publish the resolved value so
    // both sides agree even when the default (not the environment) supplied it.
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", idle_pc);
#ifdef _WIN32
    _putenv_s("COLORS_IDLE_PC", buffer);
#else
    setenv("COLORS_IDLE_PC", buffer, 1);
#endif
  }
  return idle_pc;
}

// ---------------------------------------------------------------------------
// Automatic gamepad input
//
// Sonic Colors is a Wii title, but the recompiled runtime drives it through the
// emulated GameCube pad.  The emulated Wii Remote is a per-title default in
// Dolphin that the game would otherwise prefer; on this runtime it only adds
// input plumbing the title never needs.  Turning it off leaves the GameCube
// pad as the single controller, which is also what the keyboard defaults and
// NetPlay pad buffers expect.
//
// The GameCube pad's default profile is keyboard-only.  To let a user plug in
// an SDL gamepad without losing that keyboard profile, the SDL bindings are
// appended to each existing expression with the logical-or operator rather
// than replacing the expression or changing the pad's default device.
// ---------------------------------------------------------------------------

using moderngekko::Action;
using moderngekko::Tuning;


struct GamepadInputState {
  // Controller qualifier assigned to GameCube pad 1..4. Empty means free.
  std::array<std::string, 4> ports;
  // Every device we have ever auto-bound, so later hotplug events can remove
  // stale SDL terms without disturbing keyboard terms.
  std::set<std::string> auto_devices;
  Tuning tuning;
};

struct PadControl {
  PadGroup group;
  std::string_view name;
  Action action;
  bool digital = false;
};

constexpr PadControl PAD_CONTROLS[] = {
    {PadGroup::Buttons, GCPad::A_BUTTON, Action::A, true},
    {PadGroup::Buttons, GCPad::B_BUTTON, Action::B, true},
    {PadGroup::Buttons, GCPad::X_BUTTON, Action::X, true},
    {PadGroup::Buttons, GCPad::Y_BUTTON, Action::Y, true},
    {PadGroup::Buttons, GCPad::Z_BUTTON, Action::Z, true},
    {PadGroup::Buttons, GCPad::START_BUTTON, Action::Start, true},
    {PadGroup::Triggers, GCPad::L_DIGITAL, Action::L, true},
    {PadGroup::Triggers, GCPad::R_DIGITAL, Action::R, true},
    {PadGroup::Triggers, GCPad::L_ANALOG, Action::L},
    {PadGroup::Triggers, GCPad::R_ANALOG, Action::R},
    {PadGroup::MainStick, "Up", Action::StickUp},
    {PadGroup::MainStick, "Down", Action::StickDown},
    {PadGroup::MainStick, "Left", Action::StickLeft},
    {PadGroup::MainStick, "Right", Action::StickRight},
    {PadGroup::CStick, "Up", Action::CStickUp},
    {PadGroup::CStick, "Down", Action::CStickDown},
    {PadGroup::CStick, "Left", Action::CStickLeft},
    {PadGroup::CStick, "Right", Action::CStickRight},
    {PadGroup::DPad, "Up", Action::PadUp, true},
    {PadGroup::DPad, "Down", Action::PadDown, true},
    {PadGroup::DPad, "Left", Action::PadLeft, true},
    {PadGroup::DPad, "Right", Action::PadRight, true},
};

std::string QuoteControlExpression(std::string expression) {
  // Control names, and SDL device names, routinely contain spaces and
  // punctuation. Backticks are the expression parser's fully-qualified
  // control delimiter.
  std::ranges::replace(expression, '`', '\'');
  return "`" + expression + "`";
}

std::string MakeSdlControlExpression(const std::string &device,
                                     std::string_view control) {
  return QuoteControlExpression(device + ":" + std::string(control));
}

// Removes every top-level OR term that reads DEVICE, leaving the others
// (including the keyboard's) as they are.
std::string RemoveDeviceTerms(const std::string &expression,
                              const std::string &device) {
  const std::string reads_device = "`" + device + ":";
  std::string result;
  for (std::size_t start = 0; start <= expression.size();) {
    const std::size_t separator =
        std::min(expression.find(" | ", start), expression.size());
    const std::string term = expression.substr(start, separator - start);
    if (!term.empty() && term.find(reads_device) == std::string::npos) {
      if (!result.empty())
        result += " | ";
      result += term;
    }
    start = separator + 3;
  }
  return result;
}

ControllerEmu::Control *FindControl(GCPad *pad, PadGroup group,
                                    std::string_view name) {
  ControllerEmu::ControlGroup *const controls = pad->GetGroup(group);
  if (controls) {
    for (const auto &control : controls->controls) {
      if (std::string_view(control->name) == name)
        return control.get();
    }
  }
  return nullptr;
}

void AddTerm(ControllerEmu::Control *control, const std::string &term) {
  std::string expression = control->control_ref->GetExpression();
  if (!expression.empty())
    expression += " | ";
  control->control_ref->SetExpression(expression + term);
}

void ApplyGamepadBindings(GCPad *pad, const std::string &device,
                          const Tuning &tuning) {
  for (const PadControl &pad_control : PAD_CONTROLS) {
    const std::string &source =
        tuning.gamepad[static_cast<std::size_t>(pad_control.action)];
    ControllerEmu::Control *const control =
        FindControl(pad, pad_control.group, pad_control.name);
    if (!control || source.empty())
      continue;
    std::string term = MakeSdlControlExpression(device, source);
    if (pad_control.digital && source.starts_with("Trigger"))
      term = fmt::format("({} > {:.2f})", term, tuning.trigger_threshold / 100.0);
    AddTerm(control, term);
  }
  if (ControllerEmu::Control *const motor =
          FindControl(pad, PadGroup::Rumble, "Motor");
      motor && tuning.vibration)
    AddTerm(motor, MakeSdlControlExpression(device, "Motor"));
}

void ApplyStickSettings(GCPad *pad, const Tuning &tuning) {
  for (const PadGroup group : {PadGroup::MainStick, PadGroup::CStick}) {
    ControllerEmu::ControlGroup *const stick = pad->GetGroup(group);
    if (!stick)
      continue;
    for (const char *direction : {"Up", "Down", "Left", "Right"}) {
      if (ControllerEmu::Control *const control =
              FindControl(pad, group, direction))
        control->control_ref->range = tuning.stick_range / 100.0;
    }
    for (const auto &setting : stick->numeric_settings) {
      if (std::string_view(setting->GetININame()) == "Dead Zone" &&
          setting->GetType() == ControllerEmu::SettingType::Double)
        static_cast<ControllerEmu::NumericSetting<double> *>(setting.get())
            ->SetValue(tuning.stick_deadzone);
    }
  }
}

std::vector<std::string> ConnectedSdlGamepads() {
  std::vector<std::string> devices;
  for (const auto &device : g_controller_interface.GetAllDevices()) {
    if (device->GetSource() != "SDL")
      continue;
    ciface::Core::DeviceQualifier qualifier;
    qualifier.FromDevice(device.get());
    devices.push_back(qualifier.ToString());
  }
  return devices;
}

void ApplyAutomaticGamepadMappings(GamepadInputState &state) {
  if (!Pad::IsInitialized())
    return;

  InputConfig *config = Pad::GetConfig();
  if (!config)
    return;

  const std::vector<std::string> gamepads = ConnectedSdlGamepads();
  const auto lock = ControllerEmu::EmulatedController::GetStateLock();

  // Free the ports of controllers that are no longer connected.
  for (std::string &assigned : state.ports) {
    if (!assigned.empty() &&
        std::ranges::find(gamepads, assigned) == gamepads.end())
      assigned.clear();
  }

  // Remember every device we have bound so old SDL terms can be removed later.
  for (const std::string &device : gamepads)
    state.auto_devices.insert(device);

  // Assign newly connected controllers to the lowest free port. Existing
  // assignments are preserved, so connecting a second pad gives it port 2
  // instead of letting it (or the enumeration order) take over port 1.
  bool changed = false;
  for (const std::string &device : gamepads) {
    if (std::ranges::find(state.ports, device) != state.ports.end())
      continue;
    const auto free = std::ranges::find(state.ports, std::string{});
    if (free == state.ports.end())
      break;
    *free = device;
    changed = true;
  }

  // Rebuild the SDL terms on each pad: strip every auto-bound controller,
  // then add the one assigned to this port. Keyboard terms are never touched.
  const int pad_count =
      std::min<int>(config->GetControllerCount(),
                    static_cast<int>(state.ports.size()));
  for (int i = 0; i < pad_count; ++i) {
    auto *pad = static_cast<GCPad *>(config->GetController(i));
    if (!pad)
      continue;
    for (const PadGroup group :
         {PadGroup::Buttons, PadGroup::Triggers, PadGroup::MainStick,
          PadGroup::CStick, PadGroup::DPad, PadGroup::Rumble}) {
      ControllerEmu::ControlGroup *const controls = pad->GetGroup(group);
      if (!controls)
        continue;
      for (const auto &control : controls->controls) {
        std::string expression = control->control_ref->GetExpression();
        for (const std::string &device : state.auto_devices)
          expression = RemoveDeviceTerms(expression, device);
        control->control_ref->SetExpression(std::move(expression));
      }
    }
    const std::string &assigned =
        state.ports[static_cast<std::size_t>(i)];
    if (!assigned.empty()) {
      ApplyGamepadBindings(pad, assigned, state.tuning);
      ApplyStickSettings(pad, state.tuning);
    }
    pad->UpdateReferences(g_controller_interface);
  }

  if (changed) {
    for (std::size_t i = 0; i < state.ports.size(); ++i) {
      if (!state.ports[i].empty())
        std::fprintf(stderr, "[input] gamepad port %zu: %s\n", i + 1,
                     state.ports[i].c_str());
    }
  }
}

void DisableVirtualWiimotes() {
  for (int i = 0; i < 5; ++i)
    Config::SetBase(Config::GetInfoForWiimoteSource(i), WiimoteSource::None);
  std::fprintf(stderr,
               "[input] virtual Wii Remote disabled; using the GameCube pad\n");
}

void EnableGameCubePadPorts() {
  // Dolphin only plugs a GameCube pad into SI channel 0 by default; channels
  // 1-3 are left empty.  The game cannot see a pad on ports 2-4 until the
  // matching SI device exists, even when the GCPad config is fully bound.
  for (int i = 0; i < 4; ++i)
    Config::SetBase(Config::GetInfoForSIDevice(i),
                    SerialInterface::SIDEVICE_GC_CONTROLLER);
  std::fprintf(stderr,
               "[input] GameCube pad ports 1-4 enabled on the serial interface\n");
}
} // namespace

std::vector<std::string> Host_GetPreferredLocales() { return {}; }
void Host_PPCSymbolsChanged() {}
void Host_PPCBreakpointsChanged() {}
bool Host_UIBlocksControllerState() { return false; }
void Host_Message(HostMessageID id) {
  if (id == HostMessageID::WMUserStop && s_platform)
    s_platform->Stop();
}
void Host_UpdateTitle(const std::string &) {
  if (!s_platform)
    return;

  std::string title = s_window_title;
  if (s_show_fps_in_title &&
      s_platform->GetWindowSystemInfo().type != WindowSystemType::Headless)
    title = FormatWindowTitle(
        title, Core::System::GetInstance().GetPerfMetrics().GetFPS());
  s_platform->SetTitle(title);
}
void Host_UpdateDisasmDialog() {}
void Host_JitCacheInvalidation() {}
void Host_JitProfileDataWiped() {}
void Host_RequestRenderWindowSize(int, int) {}
bool Host_RendererHasFocus() {
  return !s_platform || s_platform->IsWindowFocused();
}
bool Host_RendererHasFullFocus() { return Host_RendererHasFocus(); }
bool Host_RendererIsFullscreen() {
  return s_platform && s_platform->IsWindowFullscreen();
}
bool Host_TASInputHasFocus() { return false; }
void Host_YieldToUI() {}
void Host_TitleChanged() {}
void Host_UpdateDiscordClientID(const std::string &) {}
bool Host_UpdateDiscordPresenceRaw(const std::string &, const std::string &,
                                   const std::string &, const std::string &,
                                   const std::string &, const std::string &,
                                   std::int64_t, std::int64_t, int, int) {
  return false;
}
std::unique_ptr<GBAHostInterface>
Host_CreateGBAHost(std::weak_ptr<HW::GBA::Core>) {
  return nullptr;
}

namespace moderngekko {
namespace {
struct RuntimeAutomationState
{
  mutable std::mutex mutex;
  std::atomic<std::uint64_t> frame_count{0};
  std::atomic<std::uint64_t> present_count{0};
  std::uint64_t processed_commands = 0;
  std::string last_command;
  std::string last_error;
};

void EnsureAutomationDirectories(const std::filesystem::path& root)
{
  if (root.empty())
    return;
  std::error_code ec;
  std::filesystem::create_directories(root / "commands", ec);
  std::filesystem::create_directories(root / "processed", ec);
  std::filesystem::create_directories(root / "failed", ec);
}

void SetAutomationError(RuntimeAutomationState& state, std::string message)
{
  std::lock_guard lock(state.mutex);
  state.last_error = std::move(message);
}

void MarkAutomationCommand(RuntimeAutomationState& state, std::string command_name)
{
  std::lock_guard lock(state.mutex);
  ++state.processed_commands;
  state.last_command = std::move(command_name);
  state.last_error.clear();
}

void ClearAutomationPad(int port)
{
  for (int control = static_cast<int>(ciface::Touch::FIRST_GC_CONTROL);
       control <= static_cast<int>(ciface::Touch::LAST_WII_CONTROL); ++control)
  {
    ciface::Touch::SetControlState(
        port, static_cast<ciface::Touch::ControlID>(control), 0.0);
  }
}

void ApplyAutomationPad(const automation::PadState& pad)
{
  ClearAutomationPad(pad.port);
  for (std::size_t index = 0; index < pad.controls.size(); ++index)
  {
    ciface::Touch::SetControlState(
        pad.port,
        static_cast<ciface::Touch::ControlID>(
            static_cast<int>(ciface::Touch::FIRST_GC_CONTROL) +
            static_cast<int>(index)),
        pad.controls[index]);
  }
}

std::filesystem::path NormalizeScreenshotPath(const std::filesystem::path& path)
{
  if (!path.has_extension())
    return path.string() + ".png";
  return path;
}

void SaveAutomationScreenshot(const std::filesystem::path& path)
{
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  const Core::CPUThreadGuard guard(Core::System::GetInstance());
  if (g_frame_dumper)
    g_frame_dumper->SaveScreenshot(path.string());
}

std::optional<RuntimeError> ReadAutomationMemory(const std::filesystem::path& path, u32 address,
                                                 u32 size)
{
  auto& system = Core::System::GetInstance();
  const Core::CPUThreadGuard guard(system);
  const u8* source = system.GetMemory().GetPointerForRange(address, size);
  if (!source)
  {
    return RuntimeError{RuntimeErrorCode::InvalidState,
                        fmt::format("guest range {:#010x}+{} is not readable", address, size)};
  }

  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  if (ec)
  {
    return RuntimeError{RuntimeErrorCode::InitializationFailed,
                        "could not create memory output directory: " + ec.message()};
  }

  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!output)
  {
    return RuntimeError{RuntimeErrorCode::InitializationFailed,
                        "could not open memory output file"};
  }
  output.write(reinterpret_cast<const char*>(source), size);
  if (!output)
  {
    return RuntimeError{RuntimeErrorCode::InitializationFailed,
                        "could not write memory output file"};
  }
  return {};
}

std::optional<RuntimeError> WriteAutomationMemory(u32 address,
                                                  const std::vector<std::uint8_t>& data)
{
  auto& system = Core::System::GetInstance();
  const Core::CPUThreadGuard guard(system);
  if (!system.GetMemory().GetPointerForRange(address, data.size()))
  {
    return RuntimeError{
        RuntimeErrorCode::InvalidState,
        fmt::format("guest range {:#010x}+{} is not writable", address, data.size())};
  }
  system.GetMemory().CopyToEmu(address, data.data(), data.size());
  return {};
}

std::optional<RuntimeError> ApplyAutomationCommand(Runtime& runtime,
                                                   RuntimeAutomationState& state,
                                                   const automation::Command& command,
                                                   std::stop_token stop_token)
{
  auto& system = Core::System::GetInstance();
  switch (command.type)
  {
  case automation::CommandType::Pad:
    ApplyAutomationPad(command.pad);
    break;
  case automation::CommandType::PadFrames:
  {
    if (Core::GetState(system) != Core::State::Running)
    {
      return RuntimeError{RuntimeErrorCode::InvalidState,
                          "pad_frames requires a running emulated core"};
    }
    std::uint64_t first_frame = state.frame_count.load(std::memory_order_relaxed);
    ApplyAutomationPad(command.pad);
    while (!stop_token.stop_requested())
    {
      const std::uint64_t current_frame =
          state.frame_count.load(std::memory_order_relaxed);
      if (current_frame < first_frame)
        first_frame = current_frame;
      else if (current_frame - first_frame >= command.frames)
        break;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ClearAutomationPad(command.pad.port);
    break;
  }
  case automation::CommandType::ClearPad:
    ClearAutomationPad(command.pad.port);
    break;
  case automation::CommandType::Pause:
    if (auto error = runtime.Pause())
      return error;
    break;
  case automation::CommandType::Resume:
    if (auto error = runtime.Resume())
      return error;
    break;
  case automation::CommandType::SaveState:
    std::filesystem::create_directories(command.path.parent_path());
    State::SaveAs(system, command.path.string());
    break;
  case automation::CommandType::LoadState:
    State::LoadAs(system, command.path.string());
    break;
  case automation::CommandType::Screenshot:
    SaveAutomationScreenshot(NormalizeScreenshotPath(command.path));
    break;
  case automation::CommandType::ReadMemory:
    if (auto error = ReadAutomationMemory(command.path, command.address, command.size))
      return error;
    break;
  case automation::CommandType::WriteMemory:
    if (auto error = WriteAutomationMemory(command.address, command.data))
      return error;
    break;
  case automation::CommandType::Stop:
    runtime.RequestStop();
    break;
  }
  MarkAutomationCommand(state, command.source_name);
  return {};
}

bool AutomationCommandNeedsReadyCore(automation::CommandType type)
{
  switch (type)
  {
  case automation::CommandType::Pause:
  case automation::CommandType::Resume:
  case automation::CommandType::SaveState:
  case automation::CommandType::LoadState:
  case automation::CommandType::Screenshot:
  case automation::CommandType::ReadMemory:
  case automation::CommandType::WriteMemory:
  case automation::CommandType::PadFrames:
    return true;
  case automation::CommandType::Pad:
  case automation::CommandType::ClearPad:
  case automation::CommandType::Stop:
    return false;
  }
  return true;
}

bool AutomationCoreIsReady()
{
  const auto state = Core::GetState(Core::System::GetInstance());
  return state == Core::State::Running || state == Core::State::Paused;
}

void MoveAutomationCommand(const std::filesystem::path& source, const std::filesystem::path& root,
                           const char* destination_directory)
{
  std::error_code ec;
  const std::filesystem::path destination =
      root / destination_directory / source.filename();
  std::filesystem::remove(destination, ec);
  ec.clear();
  std::filesystem::rename(source, destination, ec);
  if (ec)
  {
    ec.clear();
    std::filesystem::copy_file(source, destination,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (!ec)
      std::filesystem::remove(source, ec);
  }
}

template <typename ImplT>
void WriteAutomationStatus(const std::filesystem::path& root, ImplT& impl)
{
  automation::Status status;
  const auto core_state = impl.booted ? Core::GetState(Core::System::GetInstance())
                                      : Core::State::Uninitialized;
  status.state = core_state == Core::State::Paused
                     ? "paused"
                     : (core_state == Core::State::Running ? "running" : "stopped");
  status.booted = impl.booted;
  status.title = impl.title;
  status.game_id = impl.metadata.disc_id;
  status.game_name = impl.metadata.game_name;
  if (impl.booted)
  {
    const auto& perf = Core::System::GetInstance().GetPerfMetrics();
    status.fps = perf.GetFPS();
    status.vps = perf.GetVPS();
    status.speed = perf.GetSpeed();
  }
  status.frame_count =
      impl.automation_state.frame_count.load(std::memory_order_relaxed);
  status.present_count =
      impl.automation_state.present_count.load(std::memory_order_relaxed);
  {
    std::lock_guard lock(impl.automation_state.mutex);
    status.processed_commands = impl.automation_state.processed_commands;
    status.last_command = impl.automation_state.last_command;
    status.last_error = impl.automation_state.last_error;
  }

  const std::filesystem::path status_path = root / "status.txt";
  const std::filesystem::path temp_path = root / "status.tmp";
  std::ofstream output(temp_path, std::ios::binary | std::ios::trunc);
  output << automation::FormatStatus(status);
  output.close();
  std::error_code ec;
  std::filesystem::rename(temp_path, status_path, ec);
  if (ec)
  {
    ec.clear();
    std::filesystem::copy_file(temp_path, status_path,
                               std::filesystem::copy_options::overwrite_existing, ec);
    std::filesystem::remove(temp_path, ec);
  }
}

template <typename ImplT>
void AutomationLoop(Runtime& runtime, ImplT& impl, std::stop_token stop_token)
{
  const std::filesystem::path root = impl.config.automation.directory;
  if (root.empty())
    return;

  EnsureAutomationDirectories(root);
  auto next_status_write = std::chrono::steady_clock::now();
  while (!stop_token.stop_requested())
  {

    for (const auto& command_path : automation::ListCommandFiles(root / "commands"))
    {
      automation::Command command;
      std::string error;
      if (!automation::ParseCommandFile(command_path, &command, &error))
      {
        SetAutomationError(impl.automation_state,
                           command_path.filename().string() + ": " + error);
        MoveAutomationCommand(command_path, root, "failed");
        continue;
      }

      if (AutomationCommandNeedsReadyCore(command.type) && !AutomationCoreIsReady())
        break;

      if (!command.path.empty())
        command.path = automation::ResolveControlPath(root, command.path);

      if (auto runtime_error =
              ApplyAutomationCommand(runtime, impl.automation_state, command, stop_token))
      {
        SetAutomationError(impl.automation_state,
                           command.source_name + ": " + runtime_error->message);
        MoveAutomationCommand(command_path, root, "failed");
        continue;
      }

      MoveAutomationCommand(command_path, root, "processed");
    }

    const auto now = std::chrono::steady_clock::now();
    if (now >= next_status_write)
    {
      WriteAutomationStatus(root, impl);
      next_status_write = now + std::chrono::milliseconds(200);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }

  WriteAutomationStatus(root, impl);
}

}  // namespace

namespace {
// Dolphin picks these up between frames, so they also apply to a running game.
void ApplyGraphicsSettings(const GraphicsSettings &graphics) {
  // The game draws for about 16:9. The projection is made to fit the shape of the
  // picture exactly, so a wide one shows more of the level and nothing is distorted.
  const std::string &aspect_ratio = graphics.aspect_ratio;
  const bool fill_window = aspect_ratio == "Fill";
  Config::SetBase(Config::GFX_ASPECT_RATIO,
                  fill_window             ? AspectMode::Stretch
                  : aspect_ratio == "4:3" ? AspectMode::ForceStandard
                                          : AspectMode::ForceWide);
  Config::SetBase(Config::GFX_WIDESCREEN_HACK, true);
  const auto anisotropy = [&] {
    switch (graphics.anisotropic_filtering) {
    case 16:
      return AnisotropicFilteringMode::Force16x;
    case 8:
      return AnisotropicFilteringMode::Force8x;
    case 4:
      return AnisotropicFilteringMode::Force4x;
    case 2:
      return AnisotropicFilteringMode::Force2x;
    default:
      return AnisotropicFilteringMode::Default;
    }
  }();
  Config::SetBase(Config::GFX_ENHANCE_MAX_ANISOTROPY, anisotropy);
  Config::SetBase(Config::GFX_MODS_ENABLE, graphics.graphics_mods);
  Config::SetBase(Config::GFX_HIRES_TEXTURES,
                  graphics.custom_textures);

  // Render the EFB at the window's draw-rectangle size, then apply the user's
  // fractional scale on top of it. This keeps the picture filling the window
  // while allowing e.g. 1080p at 80% to render internally at 1536x864.
  const float internal_resolution_scale =
      std::clamp(graphics.internal_resolution_scale.value_or(1.0f),
                 0.5f, 2.0f);
  Config::SetBase(Config::GFX_EFB_SCALE, EFB_SCALE_EXACT_WINDOW);
  Config::SetBase(Config::GFX_EFB_SCALE_MULTIPLIER, internal_resolution_scale);
  std::fprintf(stderr, "[video] internal resolution: %.0f%% of window size\n",
               internal_resolution_scale * 100.0f);
  const AntiAliasingSelection anti_aliasing =
      ParseAntiAliasingSelection(graphics.anti_aliasing);
  Config::SetBase(Config::GFX_MSAA, anti_aliasing.samples);
  Config::SetBase(Config::GFX_SSAA, anti_aliasing.supersampling);
  if (anti_aliasing.samples <= 1)
    std::fprintf(stderr, "[video] anti-aliasing: none\n");
  else
    std::fprintf(stderr, "[video] anti-aliasing: %ux %s\n",
                 anti_aliasing.samples,
                 anti_aliasing.supersampling ? "SSAA" : "MSAA");
}

void ApplyPictureTuning(const Tuning &tuning) {
  const auto pick = [](const std::string &value, auto fallback,
                       std::initializer_list<std::pair<const char *, decltype(fallback)>>
                           options) {
    for (const auto &[name, option] : options) {
      if (value == name)
        return option;
    }
    return fallback;
  };

  Config::SetBase(Config::GFX_ENHANCE_FORCE_TEXTURE_FILTERING,
                  pick(tuning.texture_filtering, TextureFilteringMode::Default,
                       {{"Sharp", TextureFilteringMode::Nearest},
                        {"Smooth", TextureFilteringMode::Linear}}));
  Config::SetBase(Config::GFX_ENHANCE_OUTPUT_RESAMPLING,
                  pick(tuning.output_scaling, OutputResamplingMode::Default,
                       {{"Bicubic", OutputResamplingMode::CatmullRom},
                        {"Sharp", OutputResamplingMode::SharpBilinear},
                        {"Area", OutputResamplingMode::AreaSampling}}));
  Config::SetBase(Config::GFX_DISABLE_FOG, !tuning.fog);
  Config::SetBase(Config::GFX_ENABLE_PIXEL_LIGHTING, tuning.pixel_lighting);
  Config::SetBase(Config::GFX_ENHANCE_FORCE_TRUE_COLOR, tuning.true_color);
  Config::SetBase(Config::GFX_ENHANCE_DISABLE_COPY_FILTER, !tuning.flicker_filter);

  // The extra pass over the picture is only worth its cost when it does something.
  const Tuning neutral;
  const bool adjusts_picture = tuning.brightness != neutral.brightness ||
                               tuning.contrast != neutral.contrast ||
                               tuning.saturation != neutral.saturation ||
                               tuning.gamma != neutral.gamma ||
                               tuning.sharpness != neutral.sharpness;
  VideoCommon::PostProcessingConfiguration::SetOverrides(
      {{"BRIGHTNESS", tuning.brightness / 100.0f},
       {"CONTRAST", tuning.contrast / 100.0f},
       {"SATURATION", tuning.saturation / 100.0f},
       {"GAMMA", tuning.gamma / 100.0f},
       {"SHARPNESS", tuning.sharpness / 100.0f}});
  Config::SetBase(Config::GFX_ENHANCE_POST_SHADER,
                  std::string(adjusts_picture ? "PictureControls" : ""));

  Config::SetBase(Config::GFX_HIRES_TEXTURE_HALVINGS,
                  pick(tuning.texture_quality, 0, {{"Half", 1}, {"Quarter", 2}}));
  Config::SetBase(Config::GFX_HIRES_TEXTURE_COMPRESSION, tuning.compress_textures);
  Config::SetBase(Config::GFX_CACHE_HIRES_TEXTURES, tuning.preload_textures);

  VideoCommon::g_adaptive_resolution.SetEnabled(tuning.adaptive_resolution);

  Config::SetBase(Config::GFX_SHADER_COMPILATION_MODE,
                  pick(tuning.shader_mode, ShaderCompilationMode::AsynchronousUberShaders,
                       {{"Skip", ShaderCompilationMode::AsynchronousSkipRendering},
                        {"Wait", ShaderCompilationMode::Synchronous}}));
  Config::SetBase(Config::GFX_SAFE_TEXTURE_CACHE_COLOR_SAMPLES,
                  pick(tuning.texture_checks, 128, {{"Medium", 512}, {"Exact", 0}}));
  Config::SetBase(Config::GFX_HACK_SKIP_EFB_COPY_TO_RAM, !tuning.exact_effects);
}

// Set while the game shows the logo it starts with, see logo_hook.
std::atomic<bool> s_shows_first_logo{false};

// Clock, speed and cheats would let the players of a network game drift apart.
void ApplyGameTuning(const Tuning &tuning, bool netplay) {
  const int cpu_clock = netplay ? 100 : tuning.cpu_clock;
  Config::SetBase(Config::MAIN_OVERCLOCK_ENABLE, cpu_clock != 100);
  Config::SetBase(Config::MAIN_OVERCLOCK, cpu_clock / 100.0f);
  // 0 is as fast as possible.
  const int speed = netplay ? 100 : s_shows_first_logo ? 0 : tuning.game_speed;
  Config::SetBase(Config::MAIN_EMULATION_SPEED, speed / 100.0f);
  FramePacing::SetLockToDisplay(tuning.display_sync && speed == 100 && !netplay);
}

u32 CheatBits(const Tuning &tuning) {
  return (tuning.cheat_boost ? COLORS_CHEAT_BOOST : 0) |
         (tuning.cheat_rings ? COLORS_CHEAT_RINGS : 0) |
         (tuning.cheat_invincible ? COLORS_CHEAT_INVINCIBLE : 0) |
         (tuning.cheat_lives ? COLORS_CHEAT_LIVES : 0) |
         (tuning.cheat_freeze_time ? COLORS_CHEAT_FREEZE_TIME : 0) |
         (tuning.cheat_moon_jump ? COLORS_CHEAT_MOON_JUMP : 0) |
         (tuning.cheat_unlock_stages ? COLORS_CHEAT_UNLOCK_STAGES : 0) |
         (tuning.cheat_super_sonic ? COLORS_CHEAT_SUPER_SONIC : 0) |
         (tuning.closer_camera ? COLORS_CLOSER_CAMERA : 0) | COLORS_CAMERA_SPEED;
}

void ApplyStatsOverlay(bool show) {
  Config::SetBase(Config::GFX_SHOW_FPS, show);
  Config::SetBase(Config::GFX_SHOW_VPS, show);
  Config::SetBase(Config::GFX_SHOW_SPEED, show);
  Config::SetBase(Config::GFX_SHOW_INTERNAL_RESOLUTION, show);
}
} // namespace

struct Runtime::Impl {
  RuntimeConfig config;
  GameMetadata metadata;
  std::string title;
  std::unique_ptr<Platform> platform;
  std::unique_ptr<ModManager> mods;
  Common::EventHook state_hook;
  Common::EventHook gamepad_hotplug_hook;
  GamepadInputState gamepad_state;
  // The native module, opened a second time to reach its cheat switches.
  Common::DynamicLibrary module;
  std::atomic<u32> *cheats = nullptr;
  bool ui_initialized = false;
  bool controllers_initialized = false;
  bool booted = false;
  std::atomic<bool> running{false};
  RuntimeAutomationState automation_state;
  Common::EventHook present_hook;
  Common::EventHook cheat_hook;
  Common::EventHook picture_hook;
  Common::EventHook logo_hook;
  bool network_game = false;
  bool automation_registered = false;
  std::jthread automation_thread;
  std::jthread input_sync_thread;
};

namespace detail {
void SetExternalUICommon(bool external) {
  std::lock_guard lock(s_runtime_mutex);
  s_external_ui_common = external;
}

void SetBootSessionData(std::unique_ptr<BootSessionData> boot_session_data) {
  std::lock_guard lock(s_runtime_mutex);
  s_boot_session_data = std::move(boot_session_data);
}
} // namespace detail

ModuleSource ModuleSource::DynamicPath(std::filesystem::path path) {
  ModuleSource source;
  source.kind = Kind::DynamicPath;
  source.path = std::move(path);
  return source;
}

ModuleSource
ModuleSource::AttachedDescriptor(const ModernGekkoModuleDesc *descriptor) {
  ModuleSource source;
  source.kind = Kind::AttachedDescriptor;
  source.descriptor = descriptor;
  return source;
}

Runtime::Runtime(std::unique_ptr<Impl> impl) : m_impl(std::move(impl)) {}

RuntimeCreateResult Runtime::Create(RuntimeConfig config) {
  std::lock_guard lock(s_runtime_mutex);
  if (s_runtime_active)
    return {
        {},
        RuntimeError{RuntimeErrorCode::AlreadyActive,
                     "only one ModernGekko runtime may be active per process"}};

  GameInspectResult inspected = InspectGame(config.game_root);
  if (!inspected)
    return {{}, RuntimeError{RuntimeErrorCode::InvalidGame, inspected.error}};

  const ModernGekkoModuleRequirements requirements = {
      MODERNGEKKO_CPU_ABI_VERSION, static_cast<std::uint32_t>(sizeof(CPUState)),
      inspected.metadata->disc_id.c_str()};
  ModuleLibrary validation_library;
  ModuleLoadResult module_result{};
  if (config.module.kind == ModuleSource::Kind::DynamicPath)
    module_result =
        validation_library.Open(config.module.path.string(), requirements);
  else if (config.module.kind == ModuleSource::Kind::AttachedDescriptor)
    module_result =
        validation_library.Attach(config.module.descriptor, requirements);
  else if (!config.allow_interpreter)
    return {
        {},
        RuntimeError{
            RuntimeErrorCode::ModuleRequired,
            "no native module was supplied; use allow_interpreter explicitly"}};

  if (config.module.kind != ModuleSource::Kind::None &&
      module_result.status != ModuleLoadStatus::Ok) {
    if (!config.allow_interpreter) {
      std::string message = "native module was rejected";
      if (module_result.status == ModuleLoadStatus::DescriptorRejected)
        message += ": " + std::string(moderngekko_module_status_string(
                              module_result.validation_status));
      return {
          {},
          RuntimeError{RuntimeErrorCode::ModuleRejected, std::move(message)}};
    }
    config.module = {};
  }
  validation_library.Close();

  auto impl = std::make_unique<Impl>();
  impl->config = std::move(config);
  impl->metadata = std::move(*inspected.metadata);
  impl->title = impl->config.window_title.value_or(
      "ModernGekko - " + impl->metadata.game_name + " [" +
      impl->metadata.disc_id + "]");
  impl->mods = std::make_unique<ModManager>();
  const ModLoadReport mod_report = impl->mods->LoadDirectories(
      impl->config.mod_directories, impl->metadata.disc_id);
  for (const ModLoadIssue &issue : mod_report.issues)
    std::fprintf(stderr, "mod rejected: %s: %s\n", issue.source.c_str(),
                 issue.message.c_str());
  for (const LoadedModInfo &mod : mod_report.loaded)
    std::fprintf(stderr, "mod loaded: %s %s\n", mod.id.c_str(),
                 mod.version.c_str());

  if (!s_external_ui_common) {
    UICommon::SetUserDirectory(impl->config.user_directory.string());
    UICommon::Init();
    impl->ui_initialized = true;
  }
  Config::SetBase(Config::MAIN_FULLSCREEN, impl->config.fullscreen);
  Config::SetBase(Config::GFX_VSYNC, impl->config.vsync);
  ApplyGraphicsSettings(impl->config.graphics);
  ApplyPictureTuning(impl->config.tuning);
  impl->network_game = s_boot_session_data != nullptr;
  ApplyGameTuning(impl->config.tuning, impl->network_game);
  impl->gamepad_state.tuning = impl->config.tuning;
  std::fprintf(stderr, "[video] graphics mods %s; custom textures %s\n",
               impl->config.graphics.graphics_mods ? "enabled" : "disabled",
               impl->config.graphics.custom_textures ? "enabled" : "disabled");

  // Game stats
  ApplyStatsOverlay(impl->config.show_stats);

  // Hide Dolphin's on-screen notifications
  Config::SetBase(Config::MAIN_OSD_MESSAGES, false);

#if defined(HAVE_X11) && !defined(HAVE_WAYLAND)
  // The vendored fork no longer ships the Wayland platform; run through
  // XWayland rather than failing to start.
  if (impl->config.window_system == WindowSystem::Wayland) {
    std::fprintf(stderr,
                 "[runtime] the Wayland platform is not built; using X11 "
                 "(XWayland)\n");
    impl->config.window_system = WindowSystem::X11;
  }
#endif

  if (impl->config.headless)
    impl->platform = Platform::CreateHeadlessPlatform();
#ifdef _WIN32
  else
    impl->platform = Platform::CreateWin32Platform();
#endif
#ifdef MODERNGEKKO_IOS
  else
    impl->platform = ios::CreatePlatform();
#endif
#ifdef MODERNGEKKO_HAVE_COCOA
  else impl->platform = Platform::CreateMacOSPlatform();
#endif
#ifdef HAVE_X11
  else if (impl->config.window_system != WindowSystem::Wayland) impl->platform =
      Platform::CreateX11Platform();
#endif
#ifdef HAVE_WAYLAND
  else if (impl->config.window_system != WindowSystem::X11) impl->platform =
      Platform::CreateWaylandPlatform();
#endif
  if (!impl->platform || !impl->platform->Init()) {
    if (impl->ui_initialized)
      UICommon::Shutdown();
    return {{},
            RuntimeError{RuntimeErrorCode::PlatformUnavailable,
                         "the requested Dolphin host platform is unavailable"}};
  }

  const WindowSystemInfo wsi = impl->platform->GetWindowSystemInfo();
  // The recompiled title runs on the emulated GameCube pad; keep the per-title
  // virtual Wii Remote out of the input path before Dolphin creates it, and
  // expose all four SI ports so pads 2-4 reach the game.
  DisableVirtualWiimotes();
  EnableGameCubePadPorts();
  UICommon::InitControllers(wsi);
  impl->controllers_initialized = true;
  // Append SDL bindings to the pad's keyboard defaults (never replacing them),
  // and do the same when a controller is plugged in later. The state keeps
  // each connected controller on the port it was first assigned to.
  ApplyAutomaticGamepadMappings(impl->gamepad_state);
  impl->gamepad_hotplug_hook =
      g_controller_interface.RegisterDevicesChangedCallback(
          [state = &impl->gamepad_state] { ApplyAutomaticGamepadMappings(*state); });
  EnsureAutomationDirectories(impl->config.automation.directory);
  if (!impl->config.automation.directory.empty()) {
    for (int port = 0; port < 4; ++port)
    {
      ciface::Touch::RegisterGameCubeInputOverrider(port);
      for (int id = ciface::Touch::FIRST_GC_CONTROL; id <= ciface::Touch::LAST_GC_CONTROL; ++id)
        ciface::Touch::SetControlState(port, static_cast<ciface::Touch::ControlID>(id), 0.0);
      ciface::Touch::RegisterWiiInputOverrider(port);
      for (int id = ciface::Touch::FIRST_WII_CONTROL; id <= ciface::Touch::LAST_WII_CONTROL; ++id)
        ciface::Touch::SetControlState(port, static_cast<ciface::Touch::ControlID>(id), 0.0);
    }
    impl->automation_registered = true;
  }
#ifdef MODERNGEKKO_IOS
  // Touch controls sit on top of whatever controller is connected to port 1.
  ciface::Touch::RegisterGameCubeInputOverrider(0);
#endif
  impl->platform->SetTitle(impl->title);

  Config::SetBase(Config::MAIN_CPU_CORE, SelectCPUCore());
  // Dolphin's "Enable Dual Core" speedhack: put the CPU and the video backend
  // on separate threads. The recompiled module runs as the CPU core, so it
  // stays on the CPU thread while the GPU thread consumes the FIFO in parallel.
  Config::SetBase(Config::MAIN_CPU_THREAD, true);
  std::fprintf(stderr, "[runtime] dual core enabled (separate CPU/GPU threads)\n");
  // The game does not depend on the drive being slow, so spare the player that.
  Config::SetBase(Config::MAIN_FAST_DISC_SPEED, true);
  Config::SetBase(Config::MAIN_STATICRECOMP_IDLE_PC,
                  ResolveIdlePc(impl->metadata.disc_id));
  if (!impl->config.graphics.backend.empty())
    Config::SetBase(Config::MAIN_GFX_BACKEND, impl->config.graphics.backend);
  else if (impl->config.headless)
    Config::SetBase(Config::MAIN_GFX_BACKEND, std::string("Null"));
#ifdef __APPLE__
  // Spins for the last millisecond of every wait. Apple's timers are precise
  // enough without, and frames are handed over well ahead of the display.
  Config::SetBase(Config::MAIN_PRECISION_FRAME_TIMING, false);
#endif
  if (const char *frame_file = std::getenv("COLORS_FRAME_LOG"))
    FramePacing::StartLog(frame_file);
  Config::SetBase(Config::GFX_CROP_TO_ASPECT_RATIO, true);
  Config::SetBase(Config::GFX_SHADER_CACHE, true);
  Config::SetBase(Config::GFX_WAIT_FOR_SHADERS_BEFORE_STARTING, true);
  const std::vector<std::string> audio_backends =
      AudioCommon::GetSoundBackends();
  if (impl->config.headless) {
    impl->config.audio.backend = BACKEND_NULLSOUND;
  } else if (impl->config.audio.backend.empty() ||
             !std::ranges::contains(audio_backends,
                                    impl->config.audio.backend)) {
    constexpr std::array preferred_backends = {
        BACKEND_AUDIOUNIT, BACKEND_CUBEB, BACKEND_PULSEAUDIO, BACKEND_ALSA};
    const auto preferred =
        std::ranges::find_if(preferred_backends, [&](const char *backend) {
          return std::ranges::contains(audio_backends, backend);
        });
    impl->config.audio.backend =
        preferred != preferred_backends.end() ? *preferred : BACKEND_NULLSOUND;
  }
  Config::SetBase(Config::MAIN_AUDIO_BACKEND, impl->config.audio.backend);
  Config::SetBase(Config::MAIN_AUDIO_VOLUME,
                  impl->config.audio.mute ? 0 : impl->config.tuning.volume);
  Config::SetBase(Config::MAIN_INPUT_BACKGROUND_INPUT,
                  impl->config.input.background_input);

  // The StaticRecomp core now owns module loading: it reads
  // STATICRECOMP_MODULE, or falls back to the user directory's
  // StaticRecompModules/g<game id>_recomp.  Model the runtime's DynamicPath
  // source that way.
  if (impl->config.module.kind == ModuleSource::Kind::DynamicPath)
  {
    const std::string module_path = impl->config.module.path.string();
#ifdef _WIN32
    _putenv_s("STATICRECOMP_MODULE", module_path.c_str());
#else
    setenv("STATICRECOMP_MODULE", module_path.c_str(), 1);
#endif
    if (impl->module.Open(module_path.c_str())) {
      static_assert(sizeof(std::atomic<u32>) == sizeof(u32));
      impl->cheats = static_cast<std::atomic<u32> *>(
          impl->module.GetSymbolAddress("colors_cheats"));
    }
    if (impl->cheats && !s_boot_session_data)
      impl->cheats->store(CheatBits(impl->config.tuning));
  }
  else if (impl->config.module.kind == ModuleSource::Kind::AttachedDescriptor)
  {
    // An in-process descriptor cannot be handed to the dlopen-based core.
    return {{}, RuntimeError{RuntimeErrorCode::ModuleRejected,
                             "attached descriptors are not supported by this "
                             "StaticRecomp runtime build; use DynamicPath"}};
  }

  s_runtime_active = true;
  s_platform = impl->platform.get();
  s_window_title = impl->title;
  s_show_fps_in_title = impl->config.show_fps_in_title;
  return {std::unique_ptr<Runtime>(new Runtime(std::move(impl))), {}};
}

Runtime::~Runtime() {
  RequestStop();
  // Drop the per-field cheat write before the CPU thread/core goes away.
  m_impl->cheat_hook = {};
  m_impl->picture_hook = {};
  m_impl->logo_hook = {};
  s_shows_first_logo = false;
  VideoCommon::s_layer_aspect_ratio = 0;
  StopAutomation();
  if (m_impl->booted) {
    Core::Stop(Core::System::GetInstance());
    Core::Shutdown(Core::System::GetInstance());
    }
  if (m_impl->automation_registered) {
    for (int port = 0; port < 4; ++port)
    {
      ciface::Touch::UnregisterGameCubeInputOverrider(port);
      ciface::Touch::UnregisterWiiInputOverrider(port);
    }
    m_impl->automation_registered = false;
  }
#ifdef MODERNGEKKO_IOS
  ciface::Touch::UnregisterGameCubeInputOverrider(0);
#endif
  m_impl->gamepad_hotplug_hook = {};
  m_impl->state_hook = {};
  if (m_impl->controllers_initialized)
    UICommon::ShutdownControllers();
  if (m_impl->ui_initialized)
    UICommon::Shutdown();
  std::lock_guard lock(s_runtime_mutex);
  s_platform = nullptr;
  s_window_title.clear();
  s_show_fps_in_title = true;
  s_runtime_active = false;
}

void Runtime::StopAutomation() {
  if (m_impl->automation_thread.joinable()) {
    m_impl->automation_thread.request_stop();
    m_impl->automation_thread.join();
  }
  m_impl->present_hook = {};
}

RuntimeRunResult Runtime::Run() {
  if (m_impl->running.exchange(true))
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::InvalidState,
                         "runtime is already running"}};

  std::unique_ptr<BootParameters> boot;
  {
    std::lock_guard lock(s_runtime_mutex);
    if (s_boot_session_data)
      boot = BootParameters::GenerateFromFile(
          PathToString(m_impl->metadata.main_dol), std::move(*s_boot_session_data));
    else if (m_impl->config.load_state_path)
      boot = BootParameters::GenerateFromFile(
          PathToString(m_impl->metadata.main_dol),
          BootSessionData(PathToString(*m_impl->config.load_state_path),
                          DeleteSavestateAfterBoot::No));
    else
      boot =
          BootParameters::GenerateFromFile(PathToString(m_impl->metadata.main_dol));
    s_boot_session_data.reset();
  }
  if (!boot) {
    m_impl->running = false;
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::BootFailed,
                         "Dolphin rejected the extracted disc"}};
  }
  m_impl->state_hook =
      Core::AddOnStateChangedCallback([this](Core::State state) {
        if (state == Core::State::Uninitialized && m_impl->platform)
          m_impl->platform->Stop();
      });
  if (!BootManager::BootCore(Core::System::GetInstance(), std::move(boot),
                             m_impl->platform->GetWindowSystemInfo())) {
    m_impl->running = false;
    return {RuntimeExitReason::BootFailed,
            RuntimeError{RuntimeErrorCode::BootFailed,
                         "Dolphin could not boot sys/main.dol"}};
  }
  m_impl->booted = true;
  if (m_impl->metadata.disc_id == "SNCE8P" &&
      Colors60FpsEnabled(m_impl->config.enable_60fps)) {
    Core::System *system = &Core::System::GetInstance();
    // vi_end_field_event runs on the CPU thread at the end of every VI field,
    // which is where Dolphin's own Action Replay engine applies codes.  Like
    // ApplyMemoryPatch(), skip the store when the byte already holds 1.
    m_impl->cheat_hook = GetVideoEvents().vi_end_field_event.Register([system] {
      Core::CPUThreadGuard guard(*system);
      for (const u32 address : COLORS_60FPS_WRITES) {
        if (!PowerPC::MMU::HostIsRAMAddress(guard, address))
          continue;
        if (PowerPC::MMU::HostRead<u8>(guard, address) != 1)
          PowerPC::MMU::HostWrite<u8>(guard, 1, address);
      }
    });
    std::fprintf(stderr, "[cheat] 60 fps Action Replay code enabled (SNCE8P)\n");
  }
  // The game shows a still logo until it has loaded, which takes 20 seconds at the
  // pace of the console, however fast the files arrive. There is nothing to hear or
  // to press meanwhile, so let it get there sooner. It is over when the archive with
  // the shared menu graphics has a name.
  if (m_impl->metadata.disc_id == "SNCE8P" && !m_impl->network_game) {
    Core::System *system = &Core::System::GetInstance();
    m_impl->logo_hook = GetVideoEvents().vi_end_field_event.Register(
        [this, system, fields = 0, over = false]() mutable {
          constexpr u32 MENU_ARCHIVE_NAME = 0x807D8778;
          // In case the game never gets any further.
          constexpr int LONGEST = 60 * 40;
          if (over)
            return;
          Core::CPUThreadGuard guard(*system);
          if (!PowerPC::MMU::HostIsRAMAddress(guard, MENU_ARCHIVE_NAME))
            return;
          over = PowerPC::MMU::HostRead<u32>(guard, MENU_ARCHIVE_NAME) != 0 ||
                 ++fields > LONGEST;
          if (s_shows_first_logo.exchange(!over) == !over)
            return;
          Core::QueueHostJob([this](Core::System &) {
            Tuning tuning;
            {
              const auto lock = ControllerEmu::EmulatedController::GetStateLock();
              tuning = m_impl->gamepad_state.tuning;
            }
            ApplyGameTuning(tuning, false);
          });
        });
  }
  // The game keeps the shape of its picture in one place. Its cameras and what it
  // leaves out because it is not in view go by it, so without this things would be
  // missing at the sides of a wide picture. Players of a network game may have
  // different screens but need the same game.
  if (m_impl->metadata.disc_id == "SNCE8P" && !m_impl->network_game) {
    Core::System *system = &Core::System::GetInstance();
    m_impl->picture_hook = GetVideoEvents().vi_end_field_event.Register([this, system] {
      constexpr u32 PICTURE_SHAPE = 0x80814BB0;
      constexpr u32 LAYER_SIZE = 0x807AB920;
      constexpr float LAYER_HEIGHT = 480.0f;
      const float wanted = VideoCommon::s_camera_aspect_ratio;
      if (wanted <= 0)
        return;
      Core::CPUThreadGuard guard(*system);
      if (!PowerPC::MMU::HostIsRAMAddress(guard, PICTURE_SHAPE))
        return;
      const u32 current = PowerPC::MMU::HostRead<u32>(guard, PICTURE_SHAPE);
      const float shape = std::bit_cast<float>(current);
      // Anything else means that the game has not set it up yet.
      if (!(shape > 1 && shape < 10))
        return;
      if (current != std::bit_cast<u32>(wanted))
        PowerPC::MMU::HostWrite<u32>(guard, std::bit_cast<u32>(wanted), PICTURE_SHAPE);
      // One camera needs more than the shape, see cheats.c.
      if (m_impl->cheats)
        m_impl->cheats->fetch_or(COLORS_WIDE_PICTURE);
      // The menus and the display in the stages are made for 16:9. In a wider
      // picture the game keeps their proportions and moves some parts outwards,
      // going by the size of this layer, which it only works out while starting.
      if (PowerPC::MMU::HostRead<u32>(guard, LAYER_SIZE + 4) != std::bit_cast<u32>(LAYER_HEIGHT))
        return;
      // When it changes, everything on the layer starts over and parts of it never come
      // back. That does no harm between two scenes, until then the renderer makes up for
      // the difference.
      float width = std::bit_cast<float>(PowerPC::MMU::HostRead<u32>(guard, LAYER_SIZE));
      if (width != LAYER_HEIGHT * wanted &&
          (VideoCommon::s_black_pictures >= 3 || !(width > 100 && width < 5000))) {
        width = LAYER_HEIGHT * wanted;
        PowerPC::MMU::HostWrite<u32>(guard, std::bit_cast<u32>(width), LAYER_SIZE);
        std::fprintf(stderr, "[video] menus and display laid out for %.2f:1\n", wanted);
      }
      VideoCommon::s_layer_aspect_ratio = width / LAYER_HEIGHT;
    });
  }
  // The emu thread calls Pad::LoadConfig() while booting, which replaces every
  // pad expression (and clears the empty pads) after Create() seeded the SDL
  // bindings.  Wait for the boot configuration to be loaded, then apply the
  // automatic gamepad mappings again.  The state leaves Starting only after
  // Pad::LoadConfig() has returned.
  m_impl->input_sync_thread = std::jthread(
      [this](std::stop_token stop_token) {
        using Core::State;
        State state = Core::GetState(Core::System::GetInstance());
        while (!stop_token.stop_requested() &&
               (state == State::Starting || state == State::Uninitialized)) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
          state = Core::GetState(Core::System::GetInstance());
        }
        if (stop_token.stop_requested())
          return;
        if (state == State::Running || state == State::Paused) {
          ApplyAutomaticGamepadMappings(m_impl->gamepad_state);
          std::fprintf(stderr,
                       "[input] controller mappings restored after boot\n");
        }
      });
  m_impl->present_hook =
      GetVideoEvents().after_present_event.Register([this](const PresentInfo &info) {
        m_impl->automation_state.frame_count.store(info.frame_count,
                                                   std::memory_order_relaxed);
        m_impl->automation_state.present_count.store(info.present_count,
                                                     std::memory_order_relaxed);
      });
  if (!m_impl->config.automation.directory.empty()) {
    m_impl->automation_thread =
        std::jthread([this](std::stop_token stop_token) {
          AutomationLoop(*this, *m_impl, std::move(stop_token));
        });
  }
  std::jthread title_thread;
  if (!m_impl->config.headless && m_impl->config.show_fps_in_title) {
    title_thread = std::jthread([](std::stop_token stop_token) {
      while (!stop_token.stop_requested()) {
        Host_UpdateTitle({});
        for (int i = 0; i < 10 && !stop_token.stop_requested(); ++i)
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
      }
    });
  }
  m_impl->platform->MainLoop();
  m_impl->cheat_hook = {};
  m_impl->picture_hook = {};
  m_impl->logo_hook = {};
  VideoCommon::s_layer_aspect_ratio = 0;
  title_thread.request_stop();
  if (title_thread.joinable())
    title_thread.join();
  m_impl->platform->SaveWindowGeometry();
  m_impl->input_sync_thread.request_stop();
  if (m_impl->input_sync_thread.joinable())
    m_impl->input_sync_thread.join();
  StopAutomation();
  Core::Stop(Core::System::GetInstance());
  Core::Shutdown(Core::System::GetInstance());
  m_impl->booted = false;
  m_impl->running = false;
  return {};
}

void Runtime::RequestStop() {
  if (m_impl && m_impl->platform)
    m_impl->platform->RequestShutdown();
}

std::optional<RuntimeError> Runtime::Pause() {
  if (!m_impl->running)
    return RuntimeError{RuntimeErrorCode::InvalidState,
                        "runtime is not running"};
  Core::SetState(Core::System::GetInstance(), Core::State::Paused);
  return {};
}

std::optional<RuntimeError> Runtime::Resume() {
  if (!m_impl->running)
    return RuntimeError{RuntimeErrorCode::InvalidState,
                        "runtime is not running"};
  Core::SetState(Core::System::GetInstance(), Core::State::Running);
  return {};
}

void Runtime::UpdateGraphics(const GraphicsSettings &graphics, bool show_stats) {
  Core::QueueHostJob([graphics, show_stats](Core::System &) {
    // Everyone who listens for changes stops the game for a moment, once is enough.
    const Config::ConfigChangeCallbackGuard guard;
    ApplyGraphicsSettings(graphics);
    ApplyStatsOverlay(show_stats);
  });
}

void Runtime::UpdateTuning(const Tuning &tuning) {
  Core::QueueHostJob([this, tuning](Core::System &system) {
    const bool netplay = NetPlay::IsNetPlayRunning();
    const Config::ConfigChangeCallbackGuard guard;
    ApplyPictureTuning(tuning);
    ApplyGameTuning(tuning, netplay);
    if (m_impl->cheats)
      m_impl->cheats->store((m_impl->cheats->load() & COLORS_WIDE_PICTURE) |
                            (netplay ? 0 : CheatBits(tuning)));
    Config::SetBase(Config::MAIN_AUDIO_VOLUME,
                    m_impl->config.audio.mute ? 0 : tuning.volume);
    AudioCommon::UpdateSoundStream(system);
    {
      const auto lock = ControllerEmu::EmulatedController::GetStateLock();
      m_impl->gamepad_state.tuning = tuning;
    }
    ApplyAutomaticGamepadMappings(m_impl->gamepad_state);
  });
}

const RuntimeConfig &Runtime::GetConfig() const { return m_impl->config; }
const GameMetadata &Runtime::GetGameMetadata() const {
  return m_impl->metadata;
}
const std::string &Runtime::GetWindowTitle() const { return m_impl->title; }
} // namespace moderngekko
