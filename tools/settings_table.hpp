#pragma once

#include "frontend_config.hpp"

#include <span>
#include <string>
#include <string_view>
#include <variant>

// One description of every setting that needs no special handling. config.ini,
// the iPhone's settings screen and the launcher all follow it, so a new setting
// only has to be added here and where the runtime applies it.
namespace moderngekko::frontend {

enum class Section { Picture, Textures, Performance, Sound, Controller, Cheats };

struct Text {
  const char *english;
  const char *german;
  const char *Get(bool use_german) const { return use_german ? german : english; }
};

struct Choice {
  const char *value;
  Text label;
};

struct Range {
  int minimum;
  int maximum;
  int step;
};

struct Setting {
  Section section;
  const char *key;
  Text label;
  Text help;
  std::variant<bool Tuning::*, int Tuning::*, std::string Tuning::*> member;
  std::span<const Choice> choices; // for texts
  Range range{};                   // for numbers, in percent
};

struct ActionInfo {
  Action action;
  const char *key;
  Text label;
};

std::span<const Setting> Settings();
std::span<const ActionInfo> Actions();
Text SectionTitle(Section section);

// Binds CONTROL to ACTION. Another action that already had it gets ACTION's old
// control in exchange, so that no action is lost by accident.
void BindControl(Bindings *bindings, Action action, std::string_view control);

// Readable name of a controller control such as "Button S".
std::string ControlLabel(std::string_view control, bool use_german);

// Reads one config.ini entry. Returns false if the key belongs to no setting.
// An invalid value is reported through ERROR and leaves the setting as it was.
bool ReadSetting(Tuning *tuning, std::string_view key, const std::string &value,
                 std::string *error);
std::string WriteSettings(const Tuning &tuning);

} // namespace moderngekko::frontend
