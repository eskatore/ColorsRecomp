#pragma once

// What the iPhone app needs from the runtime beyond the public API: a surface to
// draw on, touch input, and pausing around the background transition.

#include <memory>

class Platform;

namespace moderngekko::ios {
// The CAMetalLayer the game renders into. Set it before Runtime::Create.
void SetMetalLayer(void *layer);
// Call when the layer's bounds or scale changed.
void SurfaceResized();

// Controls of the emulated GameCube pad on port 1.
enum class Control {
  A, B, X, Y, Z, Start, Up, Down, Left, Right, L, R, StickX, StickY,
};
// Buttons are 0 or 1, the stick axes run from -1 to 1.
void SetControl(Control control, double value);
// Hands the control back to a connected controller.
void ReleaseControl(Control control);

// Pauses or resumes emulation. With wait set, returns once the change has been
// made (at most two seconds), as needed before iOS suspends GPU access.
void SetPaused(bool paused, bool wait);

// Writes frame rate and speed to stderr every five seconds.
// FRAME_FILE gets one line per picture shown; it may be null.
void SetLogPerformance(bool enabled, const char *frame_file);
// Value of NSProcessInfoThermalState, for the performance log.
void SetThermalState(int state);

// The number of pixels on the screen, for a first guess at what the GPU can do.
void SetScreenPixels(double pixels);

std::unique_ptr<Platform> CreatePlatform();
} // namespace moderngekko::ios
