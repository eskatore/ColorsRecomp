#include "settings_table.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>

using namespace moderngekko;
using namespace moderngekko::frontend;

static int g_failures = 0;

static void Check(bool condition, const std::string &what) {
  if (condition)
    return;
  std::fprintf(stderr, "failed: %s\n", what.c_str());
  ++g_failures;
}

static std::string &Bound(Bindings &bindings, Action action) {
  return bindings[static_cast<std::size_t>(action)];
}

// Reads back what WriteSettings wrote.
static Tuning Parse(const std::string &text) {
  Tuning tuning;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    const auto equals = line.find('=');
    if (equals == std::string::npos)
      continue;
    std::string error;
    Check(ReadSetting(&tuning, line.substr(0, equals), line.substr(equals + 1), &error), line);
    Check(error.empty(), line + ": " + error);
  }
  return tuning;
}

int main() {
  // Every setting survives being written and read, at a value that is not its default.
  Tuning changed;
  for (const Setting &setting : Settings()) {
    if (const auto *flag = std::get_if<bool Tuning::*>(&setting.member)) {
      changed.**flag = !(changed.**flag);
    } else if (const auto *number = std::get_if<int Tuning::*>(&setting.member)) {
      const int value = changed.**number;
      Check(value >= setting.range.minimum && value <= setting.range.maximum,
            std::string(setting.key) + ": default is out of range");
      changed.**number =
          value == setting.range.maximum ? setting.range.minimum : setting.range.maximum;
    } else {
      std::string &value = changed.*std::get<std::string Tuning::*>(setting.member);
      Check(std::ranges::any_of(setting.choices,
                                [&](const Choice &choice) { return value == choice.value; }),
            std::string(setting.key) + ": default is no option");
      value = value == setting.choices.back().value ? setting.choices.front().value
                                                    : setting.choices.back().value;
    }
  }
  Bound(changed.gamepad, Action::B) = "Trigger R";
  Bound(changed.gamepad, Action::R).clear();
  const std::string text = WriteSettings(changed);
  Check(text != WriteSettings(Tuning{}), "the changed settings differ from the defaults");
  Check(WriteSettings(Parse(text)) == text, "settings survive a round trip");

  // Wrong values are reported and change nothing.
  for (const auto &[key, value] : {std::pair{"brightness", "100000"},
                                   std::pair{"brightness", "bright"},
                                   std::pair{"fog", "maybe"},
                                   std::pair{"texture_filtering", "Blurry"},
                                   std::pair{"pad.a", "Button S` | `Button E"}}) {
    Tuning tuning;
    std::string error;
    Check(ReadSetting(&tuning, key, value, &error) && !error.empty(),
          std::string(key) + '=' + value + " is refused");
    Check(WriteSettings(tuning) == WriteSettings(Tuning{}), std::string(key) + " stays as it was");
  }
  Tuning tuning;
  std::string error;
  Check(!ReadSetting(&tuning, "no_such_setting", "1", &error), "unknown keys are left to others");

  // By default every action has a control of its own, and the face buttons are
  // the ones the HD texture pack draws.
  Bindings bindings = DefaultGamepadBindings();
  Check(std::set(bindings.begin(), bindings.end()).size() == ActionCount, "defaults are unique");
  Check(Bound(bindings, Action::B) == "Button W", "boost is on X");
  Check(Bound(bindings, Action::Z) == "Button N", "Super Sonic is on Y");

  // A control that is already in use changes places.
  BindControl(&bindings, Action::B, "Trigger R");
  Check(Bound(bindings, Action::B) == "Trigger R", "boost is on R2");
  Check(Bound(bindings, Action::R) == "Button W", "R got boost's old button");
  BindControl(&bindings, Action::B, "");
  Check(Bound(bindings, Action::B).empty(), "an action can be left unbound");
  BindControl(&bindings, Action::B, "Paddle 1");
  Check(Bound(bindings, Action::B) == "Paddle 1", "a back button can boost");
  Check(std::ranges::count(bindings, "") == 0, "nothing else lost its button");

  return g_failures ? 1 : 0;
}
