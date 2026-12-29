#pragma once

#include <array>
#include <cstddef>
#include <string>

namespace moderngekko
{
// Everything a player can bind to a controller or key.
enum class Action
{
  A, B, X, Y, Z, L, R, Start,
  StickUp, StickDown, StickLeft, StickRight,
  CStickUp, CStickDown, CStickLeft, CStickRight,
  PadUp, PadDown, PadLeft, PadRight,
  Count
};
inline constexpr std::size_t ActionCount = static_cast<std::size_t>(Action::Count);

// Controls per action, named as Dolphin's input expressions name them
// ("Button S", "Trigger R", "Left X+"). Empty leaves the action unbound.
using Bindings = std::array<std::string, ActionCount>;

// The layout for any controller with two sticks. Face buttons go by position:
// jump at the bottom, boost left, crouch right, Wisp and Super Sonic on top.
// The game's own Y, L and R have no use in it that we know of.
inline Bindings DefaultGamepadBindings()
{
  return {"Button S", "Button W", "Button E", "Shoulder L", "Button N",
          "Trigger L", "Trigger R", "Start",
          "Left Y+", "Left Y-", "Left X-", "Left X+",
          "Right Y+", "Right Y-", "Right X-", "Right X+",
          "Pad N", "Pad S", "Pad W", "Pad E"};
}

// Settings that may change while the game runs. Percentages are whole numbers.
struct Tuning
{
  // Picture
  std::string texture_filtering = "Game";  // Game, Sharp, Smooth
  std::string output_scaling = "Smooth";   // Smooth, Bicubic, Sharp, Area
  int brightness = 100;
  int contrast = 100;
  int saturation = 100;
  int gamma = 100;
  int sharpness = 0;
  bool closer_camera = false;
  bool fog = true;
  bool pixel_lighting = false;
  bool true_color = true;
  bool flicker_filter = false;

  // Textures
  std::string texture_quality = "Full";  // Full, Half, Quarter
  bool compress_textures = true;
  bool preload_textures = true;

  // Performance
  bool adaptive_resolution = true;
  std::string shader_mode = "Smooth";  // Smooth, Skip, Wait
  std::string texture_checks = "Fast";  // Fast, Medium, Exact
  bool exact_effects = false;
  bool display_sync = true;
  int cpu_clock = 100;

  // Sound
  int volume = 100;

  // Controller
  Bindings gamepad = DefaultGamepadBindings();
  int stick_deadzone = 8;
  int stick_range = 100;
  int trigger_threshold = 40;
  bool vibration = true;

  // Cheats
  bool cheat_boost = false;
  bool cheat_super_sonic = false;
  bool cheat_invincible = false;
  bool cheat_rings = false;
  bool cheat_lives = false;
  bool cheat_freeze_time = false;
  bool cheat_moon_jump = false;
  bool cheat_unlock_stages = false;
  int game_speed = 100;

  bool operator==(const Tuning&) const = default;
};
}  // namespace moderngekko
