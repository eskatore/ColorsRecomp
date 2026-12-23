#pragma once

#include "settings_table.hpp"

#include <SDL3/SDL.h>

#include <vector>

// The launcher's settings pages, shown before and during the game.
namespace moderngekko::frontend {

class SettingsView {
public:
  explicit SettingsView(bool german) : m_german(german) {}
  ~SettingsView() { StopCapture(); }
  SettingsView(const SettingsView &) = delete;
  SettingsView &operator=(const SettingsView &) = delete;

  // Draws a tab for every section into the current tab bar and changes CONFIG
  // directly. Returns true once a change is complete and should be saved.
  bool DrawTabs(ConfigResult *config, float scale);

private:
  bool DrawPicture(ConfigResult *config);
  bool DrawTextures(ConfigResult *config);
  bool DrawPerformance(ConfigResult *config);
  bool DrawSection(Section section, Tuning *tuning);
  bool DrawButtons(Tuning *tuning);
  bool DrawCapture(Tuning *tuning);

  // Starts a row with its text on the left; the caller adds the control.
  void Row(const char *label, const char *help = nullptr);
  bool Toggle(const char *label, const char *help, bool *value);

  void StartCapture(const ActionInfo *action);
  void OpenGamepads();
  void StopCapture();
  std::string PressedControl() const;

  const char *T(const char *english, const char *german) const {
    return m_german ? german : english;
  }

  bool m_german;
  float m_scale = 1;
  const ActionInfo *m_capture = nullptr;
  bool m_capture_released = false; // what opened the dialog was let go
  std::vector<SDL_Gamepad *> m_gamepads; // open only while a button is chosen
};

} // namespace moderngekko::frontend
