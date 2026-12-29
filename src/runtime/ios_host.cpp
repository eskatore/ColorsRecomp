#include "ios_host.hpp"

#include "Core/Core.h"
#include "Core/System.h"
#include "DolphinNoGUI/Platform.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/ControllerInterface/Touch/InputOverrider.h"
#include "VideoCommon/AdaptiveResolution.h"
#include "VideoCommon/FramePacing.h"
#include "VideoCommon/PerformanceMetrics.h"
#include "VideoCommon/Present.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <future>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <mach/mach.h>

namespace moderngekko::ios {
namespace {
std::atomic<void *> s_layer{nullptr};
std::atomic<bool> s_loop_running{false};
std::atomic<bool> s_log_performance{false};
std::atomic<int> s_thermal_state{0};

double MemoryInMegabytes() {
  task_vm_info_data_t info{};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
      KERN_SUCCESS)
    return 0;
  return info.phys_footprint / 1048576.0;
}

// One line every few seconds, for measuring on a device without a debugger.
void LogPerformance() {
  const auto &metrics = Core::System::GetInstance().GetPerfMetrics();
  const auto &presenter = g_presenter;
  // Processor time of all threads since the last line, 100% being one full core.
  static std::clock_t last_cpu = 0;
  static auto last_time = std::chrono::steady_clock::now();
  const std::clock_t cpu = std::clock();
  const auto time = std::chrono::steady_clock::now();
  const double seconds = std::chrono::duration<double>(time - last_time).count();
  const double load = seconds > 0 ? (cpu - last_cpu) * 100.0 / CLOCKS_PER_SEC / seconds : 0;
  last_cpu = cpu;
  last_time = time;
  const FramePacing::Summary pacing = FramePacing::TakeSummary();
  const auto gpu = VideoCommon::g_adaptive_resolution.TakeLoad();
  std::fprintf(stderr,
               "[perf] state %d, %.1f fps, late %d, dropped %d, longest %.0f ms, speed %.0f%%, possible %.0f%%, cpu %.0f%%, memory %.0f MB, "
               "thermal %d, screen %dx%d, gpu %.0f%% at most %.0f%%, scale %.0f%%\n",
               static_cast<int>(Core::GetState(Core::System::GetInstance())),
               metrics.GetFPS(), pacing.late, pacing.dropped, pacing.worst * 1000,
               metrics.GetSpeed() * 100,
               metrics.GetMaxSpeed() * 100, load, MemoryInMegabytes(), s_thermal_state.load(),
               presenter ? presenter->GetBackbufferWidth() : 0,
               presenter ? presenter->GetBackbufferHeight() : 0, gpu.average * 100, gpu.most * 100,
               gpu.factor * 100);
}

// Names connected controllers and every button or direction when it is pressed,
// for checking what a controller really sends.
void LogInputs() {
  static std::map<std::string, std::vector<bool>> pressed;
  for (const auto &device : g_controller_interface.GetAllDevices()) {
    const std::string name = device->GetQualifiedName();
    if (!name.starts_with("SDL/"))
      continue;
    const auto &inputs = device->Inputs();
    auto [entry, added] = pressed.try_emplace(name, inputs.size());
    if (added)
      std::fprintf(stderr, "[controller] %s, %zu inputs, %zu outputs\n", name.c_str(),
                   inputs.size(), device->Outputs().size());
    entry->second.resize(inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i) {
      const bool down = inputs[i]->GetState() > 0.6;
      if (down && !entry->second[i])
        std::fprintf(stderr, "[controller] pressed %s\n", inputs[i]->GetName().c_str());
      entry->second[i] = down;
    }
  }
}

// UIKit owns the window and the event loop, so this only carries the drawing
// surface and runs jobs for Dolphin's host thread.
class PlatformIOS final : public Platform {
public:
  void MainLoop() override {
    s_loop_running = true;
    auto next_log = std::chrono::steady_clock::now();
    while (m_running.IsSet()) {
      if (s_log_performance && std::chrono::steady_clock::now() >= next_log) {
        LogPerformance();
        next_log += std::chrono::seconds(5);
      }
      if (s_log_performance)
        LogInputs();
      UpdateRunningFlag();
      Core::HostDispatchJobs(Core::System::GetInstance());
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    s_loop_running = false;
  }

  WindowSystemInfo GetWindowSystemInfo() const override {
    WindowSystemInfo wsi;
    wsi.type = WindowSystemType::MacOS;
    wsi.render_surface = s_layer.load();
    return wsi;
  }
};

ciface::Touch::ControlID ToControlID(Control control) {
  using namespace ciface::Touch;
  switch (control) {
  case Control::A:
    return GCPAD_A_BUTTON;
  case Control::B:
    return GCPAD_B_BUTTON;
  case Control::X:
    return GCPAD_X_BUTTON;
  case Control::Y:
    return GCPAD_Y_BUTTON;
  case Control::Z:
    return GCPAD_Z_BUTTON;
  case Control::Start:
    return GCPAD_START_BUTTON;
  case Control::Up:
    return GCPAD_DPAD_UP;
  case Control::Down:
    return GCPAD_DPAD_DOWN;
  case Control::Left:
    return GCPAD_DPAD_LEFT;
  case Control::Right:
    return GCPAD_DPAD_RIGHT;
  case Control::L:
    return GCPAD_L_DIGITAL;
  case Control::R:
    return GCPAD_R_DIGITAL;
  case Control::StickX:
    return GCPAD_MAIN_STICK_X;
  case Control::StickY:
    return GCPAD_MAIN_STICK_Y;
  }
  return GCPAD_A_BUTTON;
}
} // namespace

void SetLogPerformance(bool enabled, const char *frame_file) {
  s_log_performance = enabled;
  if (enabled && frame_file)
    FramePacing::StartLog(frame_file);
}

void SetThermalState(int state) {
  s_thermal_state = state;
  VideoCommon::g_adaptive_resolution.SetThermalState(state);
}

void SetScreenPixels(double pixels) {
  // Measured with an iPhone 18 Pro Max, which is good for about three times its screen.
  // Others have less to draw, too. The rest is found out while playing.
  VideoCommon::g_adaptive_resolution.SetExpectedCapacity(pixels * 2.4, pixels);
}

void SetMetalLayer(void *layer) { s_layer = layer; }

void SurfaceResized() {
  if (s_loop_running && g_presenter)
    g_presenter->ResizeSurface();
}

void SetControl(Control control, double value) {
  ciface::Touch::SetControlState(0, ToControlID(control), value);
  // The triggers have a click and a travel; a touch means fully pressed.
  if (control == Control::L)
    ciface::Touch::SetControlState(0, ciface::Touch::GCPAD_L_ANALOG, value);
  if (control == Control::R)
    ciface::Touch::SetControlState(0, ciface::Touch::GCPAD_R_ANALOG, value);
}

void ReleaseControl(Control control) {
  ciface::Touch::ClearControlState(0, ToControlID(control));
  if (control == Control::L)
    ciface::Touch::ClearControlState(0, ciface::Touch::GCPAD_L_ANALOG);
  if (control == Control::R)
    ciface::Touch::ClearControlState(0, ciface::Touch::GCPAD_R_ANALOG);
}

void SetPaused(bool paused, bool wait) {
  if (!s_loop_running)
    return;
  auto done = std::make_shared<std::promise<void>>();
  std::future<void> finished = done->get_future();
  Core::QueueHostJob([paused, done](Core::System &system) {
    const Core::State from = paused ? Core::State::Running : Core::State::Paused;
    if (Core::GetState(system) == from)
      Core::SetState(system, paused ? Core::State::Paused : Core::State::Running);
    done->set_value();
  });
  if (wait)
    finished.wait_for(std::chrono::seconds(2));
}

std::unique_ptr<Platform> CreatePlatform() {
  return std::make_unique<PlatformIOS>();
}
} // namespace moderngekko::ios
