#include "launcher_settings.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace moderngekko::frontend {
namespace {
// The names in Dolphin's input expressions, in SDL's order.
constexpr std::array BUTTON_NAMES{
    "Button S", "Button E",   "Button W",   "Button N", "Back",     "Guide",    "Start",
    "Thumb L",  "Thumb R",    "Shoulder L", "Shoulder R", "Pad N",  "Pad S",    "Pad W",
    "Pad E",    "Misc 1",     "Paddle 1",   "Paddle 2", "Paddle 3", "Paddle 4", "Touchpad"};

struct AxisName {
  SDL_GamepadAxis axis;
  const char *positive;
  const char *negative; // SDL's vertical axes grow downwards
};
constexpr std::array AXIS_NAMES{
    AxisName{SDL_GAMEPAD_AXIS_LEFTX, "Left X+", "Left X-"},
    AxisName{SDL_GAMEPAD_AXIS_LEFTY, "Left Y-", "Left Y+"},
    AxisName{SDL_GAMEPAD_AXIS_RIGHTX, "Right X+", "Right X-"},
    AxisName{SDL_GAMEPAD_AXIS_RIGHTY, "Right Y-", "Right Y+"},
    AxisName{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, "Trigger L", nullptr},
    AxisName{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, "Trigger R", nullptr}};
constexpr int AXIS_PRESSED = 20000; // of 32767

struct Profile {
  Text name;
  float resolution_scale;
  const char *anti_aliasing;
  int anisotropic_filtering;
};
constexpr std::array PROFILES{Profile{{"Battery", "Akku"}, 0.5f, "None", 1},
                              Profile{{"Balanced", "Ausgewogen"}, 1.0f, "None", 4},
                              Profile{{"Quality", "Qualität"}, 1.0f, "MSAAx4", 16}};

// A list of texts; returns true when another one was picked.
template <typename Label>
bool Combo(int *selected, int count, const char *preview, const Label &label) {
  bool changed = false;
  if (ImGui::BeginCombo("##value", preview)) {
    for (int i = 0; i < count; ++i) {
      if (ImGui::Selectable(label(i), i == *selected) && i != *selected) {
        *selected = i;
        changed = true;
      }
      if (i == *selected)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  return changed;
}

bool BeginRows() {
  if (!ImGui::BeginTable("rows", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX))
    return false;
  ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 0.55f);
  ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.45f);
  return true;
}
} // namespace

void SettingsView::Row(const char *label, const char *help) {
  ImGui::TableNextRow(ImGuiTableRowFlags_None, 40 * m_scale);
  ImGui::TableNextColumn();
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(label);
  if (help) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", help);
    ImGui::PopStyleColor();
  }
  ImGui::TableNextColumn();
  ImGui::SetNextItemWidth(-FLT_MIN);
}

bool SettingsView::Toggle(const char *label, const char *help, bool *value) {
  ImGui::PushID(label);
  Row(label, help);
  const bool changed = ImGui::Checkbox("##value", value);
  ImGui::PopID();
  return changed;
}

bool SettingsView::DrawSection(Section section, Tuning *tuning) {
  bool changed = false;
  for (const Setting &setting : Settings()) {
    if (setting.section != section)
      continue;
    const char *const label = setting.label.Get(m_german);
    const char *const help = setting.help.Get(m_german);
    ImGui::PushID(setting.key);
    if (const auto *flag = std::get_if<bool Tuning::*>(&setting.member)) {
      changed |= Toggle(label, help, &(tuning->**flag));
    } else if (const auto *number = std::get_if<int Tuning::*>(&setting.member)) {
      Row(label, help);
      int &value = tuning->**number;
      if (ImGui::SliderInt("##value", &value, setting.range.minimum, setting.range.maximum, "%d %%",
                           ImGuiSliderFlags_AlwaysClamp))
        value = setting.range.minimum +
                static_cast<int>(std::lround(static_cast<float>(value - setting.range.minimum) /
                                             static_cast<float>(setting.range.step))) *
                    setting.range.step;
      changed |= ImGui::IsItemDeactivatedAfterEdit();
    } else {
      Row(label, help);
      std::string &value = tuning->*std::get<std::string Tuning::*>(setting.member);
      const auto found = std::ranges::find(setting.choices, value, [](const Choice &choice) {
        return std::string_view(choice.value);
      });
      int selected = static_cast<int>(found - setting.choices.begin());
      const auto text = [&](int i) {
        return setting.choices[static_cast<std::size_t>(i)].label.Get(m_german);
      };
      if (Combo(&selected, static_cast<int>(setting.choices.size()),
                found == setting.choices.end() ? value.c_str() : text(selected), text)) {
        value = setting.choices[static_cast<std::size_t>(selected)].value;
        changed = true;
      }
    }
    ImGui::PopID();
  }
  return changed;
}

bool SettingsView::DrawPicture(ConfigResult *config) {
  bool changed = false;
  ImGui::PushID("profile");
  Row(T("Profile", "Profil"), T("Sets resolution, edge smoothing and texture sharpness.",
                                "Setzt Auflösung, Kantenglättung und Texturschärfe."));
  for (const Profile &profile : PROFILES) {
    if (&profile != &PROFILES.front())
      ImGui::SameLine();
    if (ImGui::Button(profile.name.Get(m_german))) {
      config->resolution_scale = profile.resolution_scale;
      config->anti_aliasing = profile.anti_aliasing;
      config->anisotropic_filtering = profile.anisotropic_filtering;
      changed = true;
    }
  }
  ImGui::PopID();

  ImGui::PushID("resolution");
  Row(T("Resolution", "Auflösung"),
      T("100 % is the size of the window.", "100 % entspricht der Fenstergröße."));
  int percent = static_cast<int>(std::lround(config->resolution_scale * 100));
  if (ImGui::SliderInt("##value", &percent, 50, 200, "%d %%", ImGuiSliderFlags_AlwaysClamp))
    config->resolution_scale = static_cast<float>((percent + 2) / 5 * 5) / 100.0f;
  changed |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::PopID();

  ImGui::PushID("shape");
  Row(T("Picture shape", "Bildformat"),
      T("Fill shows more of the level instead of stretching the picture.",
        "Füllen zeigt mehr vom Level, statt das Bild zu verzerren."));
  static constexpr std::array shapes{"Fill", "16:9", "4:3"};
  int shape = static_cast<int>(std::ranges::find(shapes, config->aspect_ratio) - shapes.begin());
  const auto shape_text = [&](int i) {
    return i == 0 ? T("Fill", "Füllen") : shapes[static_cast<std::size_t>(i)];
  };
  if (Combo(&shape, static_cast<int>(shapes.size()),
            shape < static_cast<int>(shapes.size()) ? shape_text(shape) : "", shape_text)) {
    config->aspect_ratio = shapes[static_cast<std::size_t>(shape)];
    changed = true;
  }
  ImGui::PopID();

  ImGui::PushID("smoothing");
  Row(T("Edge smoothing", "Kantenglättung"));
  static constexpr std::array smoothing{"None",   "MSAAx2", "MSAAx4", "MSAAx8",
                                        "SSAAx2", "SSAAx4", "SSAAx8"};
  int level = static_cast<int>(std::ranges::find(smoothing, config->anti_aliasing) -
                               smoothing.begin());
  const auto level_text = [&](int i) {
    return i == 0 ? T("Off", "Aus") : smoothing[static_cast<std::size_t>(i)];
  };
  if (Combo(&level, static_cast<int>(smoothing.size()),
            level < static_cast<int>(smoothing.size()) ? level_text(level) : "", level_text)) {
    config->anti_aliasing = smoothing[static_cast<std::size_t>(level)];
    changed = true;
  }
  ImGui::PopID();
  changed |= DrawSection(Section::Picture, &config->tuning);
  return changed;
}

bool SettingsView::DrawTextures(ConfigResult *config) {
  bool changed = Toggle(T("HD textures", "HD-Texturen"),
                        T("From Load/Textures/SNCE8P in the user folder.",
                          "Aus Load/Textures/SNCE8P im Benutzerordner."),
                        &config->custom_textures);
  ImGui::PushID("filtering");
  Row(T("Sharpness at an angle", "Schärfe auf schrägen Flächen"));
  static constexpr std::array levels{1, 2, 4, 8, 16};
  static constexpr std::array names{"1x", "2x", "4x", "8x", "16x"};
  int level = static_cast<int>(std::ranges::find(levels, config->anisotropic_filtering) -
                               levels.begin());
  const auto text = [&](int i) {
    return i == 0 ? T("Off", "Aus") : names[static_cast<std::size_t>(i)];
  };
  if (Combo(&level, static_cast<int>(levels.size()),
            level < static_cast<int>(levels.size()) ? text(level) : "", text)) {
    config->anisotropic_filtering = levels[static_cast<std::size_t>(level)];
    changed = true;
  }
  ImGui::PopID();
  changed |= DrawSection(Section::Textures, &config->tuning);
  return changed;
}

bool SettingsView::DrawPerformance(ConfigResult *config) {
  const char *const next_start = T("Changes the next time the game starts.",
                                   "Ändert sich beim nächsten Start des Spiels.");
  bool changed = Toggle(T("60 frames per second", "60 Bilder pro Sekunde"), next_start,
                        &config->enable_60fps);
  changed |= Toggle("VSync", next_start, &config->vsync);
  changed |= Toggle(T("Start in fullscreen", "Im Vollbild starten"), next_start,
                    &config->fullscreen);
  changed |= Toggle(T("Show speed", "Leistung anzeigen"), nullptr, &config->show_stats);
  changed |= DrawSection(Section::Performance, &config->tuning);

  ImGui::PushID("backend");
  Row(T("Graphics interface", "Grafikschnittstelle"), next_start);
  const auto &backends = SupportedGraphicsBackends();
  int backend = static_cast<int>(
      std::ranges::find_if(backends,
                           [&](const auto &option) {
                             return config->graphics_backend == option.value;
                           }) -
      backends.begin());
  const auto text = [&](int i) { return backends[static_cast<std::size_t>(i)].text; };
  if (Combo(&backend, static_cast<int>(backends.size()),
            backend < static_cast<int>(backends.size()) ? text(backend)
                                                        : config->graphics_backend.c_str(),
            text)) {
    config->graphics_backend = backends[static_cast<std::size_t>(backend)].value;
    changed = true;
  }
  ImGui::PopID();
  changed |= Toggle(T("Graphics mods", "Grafik-Mods"), nullptr, &config->graphics_mods);
  return changed;
}

void SettingsView::StartCapture(const ActionInfo *action) {
  StopCapture();
  m_capture = action;
  m_capture_released = false;
  OpenGamepads();
}

void SettingsView::OpenGamepads() {
  int count = 0;
  SDL_JoystickID *const ids = SDL_GetGamepads(&count);
  for (int i = 0; i < count; ++i) {
    if (SDL_Gamepad *const gamepad = SDL_OpenGamepad(ids[i]))
      m_gamepads.push_back(gamepad);
  }
  SDL_free(ids);
}

void SettingsView::StopCapture() {
  m_capture = nullptr;
  for (SDL_Gamepad *gamepad : m_gamepads)
    SDL_CloseGamepad(gamepad);
  m_gamepads.clear();
}

std::string SettingsView::PressedControl() const {
  for (SDL_Gamepad *gamepad : m_gamepads) {
    for (std::size_t i = 0; i < BUTTON_NAMES.size(); ++i) {
      if (SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(i)))
        return BUTTON_NAMES[i];
    }
    for (const AxisName &axis : AXIS_NAMES) {
      const int value = SDL_GetGamepadAxis(gamepad, axis.axis);
      if (value > AXIS_PRESSED)
        return axis.positive;
      if (value < -AXIS_PRESSED && axis.negative)
        return axis.negative;
    }
  }
  return {};
}

bool SettingsView::DrawCapture(Tuning *tuning) {
  bool changed = false;
  if (m_capture && !ImGui::IsPopupOpen("###capture"))
    ImGui::OpenPopup("###capture");
  const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
  ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  const std::string title =
      std::string(m_capture ? m_capture->label.Get(m_german) : "") + "###capture";
  if (!ImGui::BeginPopupModal(title.c_str(), nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    return false;
  if (m_capture) {
    if (m_gamepads.empty())
      OpenGamepads(); // it may just have been connected
    ImGui::TextUnformatted(
        m_gamepads.empty() ? T("Connect a controller first.", "Zuerst einen Controller verbinden.")
                           : T("Press a button or move a stick on the controller.",
                               "Taste auf dem Controller drücken oder Stick bewegen."));
    ImGui::Spacing();
    const Action action = m_capture->action;
    const std::string control = PressedControl();
    if (control.empty()) {
      m_capture_released = true;
    } else if (m_capture_released) {
      BindControl(&tuning->gamepad, action, control);
      changed = true;
    }
    if (ImGui::Button(T("Leave unset", "Nicht belegen"))) {
      BindControl(&tuning->gamepad, action, {});
      changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(T("Cancel", "Abbrechen")) || ImGui::IsKeyPressed(ImGuiKey_Escape) || changed)
      StopCapture();
  }
  if (!m_capture)
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
  return changed;
}

bool SettingsView::DrawButtons(Tuning *tuning) {
  bool changed = false;
  if (BeginRows()) {
    for (const ActionInfo &info : Actions()) {
      ImGui::PushID(info.key);
      Row(info.label.Get(m_german));
      const std::string text =
          ControlLabel(tuning->gamepad[static_cast<std::size_t>(info.action)], m_german);
      if (ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0)))
        StartCapture(&info);
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::TextDisabled("%s", T("A button that is already in use swaps places.",
                              "Eine Taste, die schon belegt ist, tauscht den Platz."));
  if (ImGui::Button(T("Restore defaults", "Standard wiederherstellen"))) {
    tuning->gamepad = DefaultGamepadBindings();
    changed = true;
  }
  changed |= DrawCapture(tuning);
  return changed;
}

bool SettingsView::DrawTabs(ConfigResult *config, float scale) {
  m_scale = scale;
  bool changed = false;
  const auto tab = [&](const char *title, const auto &draw) {
    if (!ImGui::BeginTabItem(title))
      return;
    if (ImGui::BeginChild("page"))
      changed |= draw();
    ImGui::EndChild();
    ImGui::EndTabItem();
  };
  const auto rows = [&](const auto &draw) {
    return [&]() {
      if (!BeginRows())
        return false;
      const bool result = draw();
      ImGui::EndTable();
      return result;
    };
  };
  const auto title = [&](Section section) { return SectionTitle(section).Get(m_german); };
  tab(title(Section::Picture), rows([&] { return DrawPicture(config); }));
  tab(title(Section::Textures), rows([&] { return DrawTextures(config); }));
  tab(title(Section::Performance), rows([&] { return DrawPerformance(config); }));
  tab(title(Section::Sound), rows([&] { return DrawSection(Section::Sound, &config->tuning); }));
  tab(title(Section::Controller),
      rows([&] { return DrawSection(Section::Controller, &config->tuning); }));
  tab(T("Buttons", "Tasten"), [&] { return DrawButtons(&config->tuning); });
  tab(title(Section::Cheats), rows([&] { return DrawSection(Section::Cheats, &config->tuning); }));
  return changed;
}

} // namespace moderngekko::frontend
