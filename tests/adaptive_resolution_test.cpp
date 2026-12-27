#include "VideoCommon/AdaptiveResolution.h"

#include <algorithm>
#include <cstdio>
#include <functional>

namespace {

constexpr double PERIOD = 1.0 / 60;

struct Outcome {
  int slow = 0;       // pictures that took longer than there was time
  int slow_late = 0;  // the same, in the last quarter
  int changes = 0;
  float factor = 1;
};

// Plays PICTURES with a GPU that needs COST(picture, share of the pixels) seconds for each.
Outcome Play(VideoCommon::AdaptiveResolution &adaptive, int pictures, float scale,
             unsigned samples, bool supersampling,
             const std::function<double(int, double)> &cost) {
  Outcome outcome;
  const auto begin = [&] {
    outcome.factor = adaptive.Begin(2868.0 * scale, 1320.0 * scale, scale, samples, supersampling);
  };
  begin();
  double now = 0;
  static double s_time = 0;
  for (int i = 0; i < pictures; ++i) {
    if (adaptive.NeedsChange()) {
      begin();
      ++outcome.changes;
    }
    const double duration = cost(i, outcome.factor * outcome.factor);
    if (duration > PERIOD) {
      ++outcome.slow;
      outcome.slow_late += i >= pictures * 3 / 4;
    }
    // In two parts that overlap, as with the real one.
    const double start = s_time + now;
    adaptive.OnWork(start, start + duration * 0.6, false, adaptive.GetGeneration(), 0);
    adaptive.OnWork(start + duration * 0.5, start + duration, true, adaptive.GetGeneration(),
                    PERIOD);
    now += std::max(duration, PERIOD);
  }
  s_time += now;
  return outcome;
}

int s_failures = 0;

void Check(bool good, const char *what, const Outcome &outcome) {
  std::printf("%s %s: %d slow, %d of them late, %d changes, factor %.2f\n", good ? "ok  " : "FAIL",
              what, outcome.slow, outcome.slow_late, outcome.changes, outcome.factor);
  s_failures += !good;
}

} // namespace

int main() {
  constexpr int MINUTE = 60 * 60;
  {
    VideoCommon::AdaptiveResolution adaptive;
    const Outcome outcome =
        Play(adaptive, MINUTE, 1, 1, false, [](int, double pixels) { return 0.002 + 0.006 * pixels; });
    Check(outcome.changes == 0 && outcome.factor == 1, "enough room", outcome);
  }
  {
    // The clock follows the load, so nearly all of the time is always in use.
    VideoCommon::AdaptiveResolution adaptive;
    const Outcome outcome = Play(adaptive, MINUTE, 1, 1, false, [](int i, double pixels) {
      return (0.8 + 0.1 * (i % 3) / 2) * PERIOD * (0.2 + 0.8 * pixels);
    });
    Check(outcome.changes == 0 && outcome.factor == 1, "clock that saves power", outcome);
  }
  {
    VideoCommon::AdaptiveResolution adaptive;
    const auto cost = [](int i, double pixels) {
      return 0.002 + 0.050 * pixels * (i % 7 ? 1.0 : 1.1);
    };
    const Outcome outcome = Play(adaptive, 2 * MINUTE, 2, 4, true, cost);
    Check(outcome.slow < 90 && outcome.slow_late <= 3 && outcome.factor > 0.4f, "three times too slow",
          outcome);
    // Another choice of settings, now that it is known what the GPU can do.
    const Outcome lighter = Play(adaptive, MINUTE, 1, 1, false, [](int, double pixels) {
      return 0.002 + 0.050 * pixels / 16;
    });
    Check(lighter.slow == 0 && lighter.factor == 1, "back to light settings", lighter);
    const Outcome again = Play(adaptive, MINUTE, 2, 4, true, cost);
    Check(again.slow <= 6, "heavy settings once more", again);
  }
  {
    VideoCommon::AdaptiveResolution adaptive;
    adaptive.SetExpectedCapacity(2868.0 * 1320 * 2.4);
    const Outcome outcome = Play(adaptive, MINUTE, 2, 4, true, [](int, double pixels) {
      return 0.002 + 0.050 * pixels;
    });
    Check(outcome.slow <= 3, "first guess", outcome);
  }
  {
    // Stages differ, and loading one takes long whatever the resolution is.
    VideoCommon::AdaptiveResolution adaptive;
    const Outcome outcome = Play(adaptive, 3 * MINUTE, 1.5f, 1, false, [](int i, double pixels) {
      if (i % 3000 < 4)
        return 0.040;
      return 0.002 + (i / 3000 % 2 ? 0.022 : 0.012) * pixels;
    });
    Check(outcome.slow < 200 && outcome.factor > 0.7f, "stages that differ", outcome);
  }
  {
    // Gets hot after a minute.
    VideoCommon::AdaptiveResolution adaptive;
    const Outcome outcome = Play(adaptive, 4 * MINUTE, 1, 4, false, [](int i, double pixels) {
      return (0.003 + 0.010 * pixels) * (i < MINUTE ? 1.0 : 1.6);
    });
    Check(outcome.slow < 60 && outcome.slow_late <= 6, "hot device", outcome);
  }
  {
    VideoCommon::AdaptiveResolution adaptive;
    adaptive.SetEnabled(false);
    const Outcome outcome =
        Play(adaptive, MINUTE, 2, 4, true, [](int, double pixels) { return 0.05 * pixels; });
    Check(outcome.changes == 0 && outcome.factor == 1, "switched off", outcome);
  }
  return s_failures != 0;
}
