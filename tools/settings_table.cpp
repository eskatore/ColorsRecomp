#include "settings_table.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <sstream>

namespace moderngekko::frontend {
namespace {
constexpr Choice kFiltering[] = {{"Game", {"As the game", "Wie im Spiel"}},
                                 {"Smooth", {"Smooth", "Weich"}},
                                 {"Sharp", {"Pixels", "Pixel"}}};
constexpr Choice kScaling[] = {{"Smooth", {"Smooth", "Weich"}},
                               {"Bicubic", {"Bicubic", "Bikubisch"}},
                               {"Sharp", {"Sharp", "Scharf"}},
                               {"Area", {"Area average", "Flächenmittel"}}};
constexpr Choice kTextureQuality[] = {{"Full", {"Full", "Voll"}},
                                      {"Half", {"Half", "Halb"}},
                                      {"Quarter", {"Quarter", "Viertel"}}};
constexpr Choice kShaders[] = {{"Smooth", {"No stutter", "Ohne Ruckler"}},
                               {"Skip", {"Pop in", "Später zeigen"}},
                               {"Wait", {"Exact", "Exakt"}}};
constexpr Choice kChecks[] = {{"Fast", {"Fast", "Schnell"}},
                              {"Medium", {"Medium", "Mittel"}},
                              {"Exact", {"Exact", "Exakt"}}};

constexpr Setting kSettings[] = {
    {Section::Picture, "closer_camera", {"Camera closer to Sonic", "Kamera näher an Sonic"},
     {"Also moves back less while boosting. Off is the original camera.",
      "Geht auch beim Boosten weniger weit zurück. Aus ist die Kamera des Originals."},
     &Tuning::closer_camera, {}},
    {Section::Picture, "output_scaling", {"Scaling", "Skalierung"},
     {"How the picture is fitted to the screen when the resolution is not 100%. Area average is for more than 100%.",
      "Wie das Bild an den Bildschirm angepasst wird, wenn die Auflösung nicht 100 % ist. Flächenmittel ist für mehr als 100 %."},
     &Tuning::output_scaling, kScaling},
    {Section::Picture, "sharpness", {"Sharpness", "Schärfe"}, {}, &Tuning::sharpness, {}, {0, 100, 5}},
    {Section::Picture, "brightness", {"Brightness", "Helligkeit"}, {}, &Tuning::brightness, {}, {50, 150, 5}},
    {Section::Picture, "contrast", {"Contrast", "Kontrast"}, {}, &Tuning::contrast, {}, {50, 150, 5}},
    {Section::Picture, "saturation", {"Saturation", "Farbsättigung"}, {}, &Tuning::saturation, {}, {0, 200, 5}},
    {Section::Picture, "gamma", {"Gamma", "Gamma"}, {}, &Tuning::gamma, {}, {50, 200, 5}},
    {Section::Picture, "fog", {"Fog", "Nebel"}, {}, &Tuning::fog, {}},
    {Section::Picture, "pixel_lighting", {"Per-pixel lighting", "Beleuchtung pro Pixel"},
     {"Smoother light on characters. Costs some graphics power.",
      "Weicheres Licht auf Figuren. Kostet etwas Grafikleistung."},
     &Tuning::pixel_lighting, {}},
    {Section::Picture, "true_color", {"Smooth colour gradients", "Glatte Farbverläufe"},
     {"Off shows the console's own colour steps.", "Aus zeigt die Farbstufen der Konsole."},
     &Tuning::true_color, {}},
    {Section::Picture, "flicker_filter", {"TV flicker filter", "TV-Flimmerfilter"},
     {"The console's vertical blur.", "Die senkrechte Unschärfe der Konsole."},
     &Tuning::flicker_filter, {}},

    {Section::Textures, "texture_quality", {"Texture size", "Texturgröße"},
     {"Smaller textures from the pack need less memory.",
      "Kleinere Texturen aus dem Paket brauchen weniger Speicher."},
     &Tuning::texture_quality, kTextureQuality},
    {Section::Textures, "compress_textures", {"Compress in memory", "Im Speicher komprimieren"},
     {"A quarter of the memory with no visible difference.",
      "Ein Viertel des Speichers ohne sichtbaren Unterschied."},
     &Tuning::compress_textures, {}},
    {Section::Textures, "texture_filtering", {"Filtering", "Filterung"}, {},
     &Tuning::texture_filtering, kFiltering},
    {Section::Textures, "preload_textures", {"Load all at start", "Alle beim Start laden"},
     {"Off saves memory, but textures can appear late.",
      "Aus spart Speicher, Texturen können dann verspätet erscheinen."},
     &Tuning::preload_textures, {}},

    {Section::Performance, "adaptive_resolution", {"Always keep the speed", "Tempo immer halten"},
     {"Lowers the resolution for a moment when the settings are too much for the device.",
      "Senkt kurz die Auflösung, wenn die Einstellungen dem Gerät zu viel werden."},
     &Tuning::adaptive_resolution, {}},
    {Section::Performance, "display_sync", {"Match the display", "Ans Display anpassen"},
     {"Runs the game 0.1% faster so that every picture stays on screen equally long.",
      "Lässt das Spiel 0,1 % schneller laufen, damit jedes Bild gleich lange steht."},
     &Tuning::display_sync, {}},
    {Section::Performance, "shader_mode", {"New effects", "Neue Effekte"},
     {"What happens while an effect is prepared for the first time.",
      "Was passiert, während ein Effekt zum ersten Mal vorbereitet wird."},
     &Tuning::shader_mode, kShaders},
    {Section::Performance, "texture_checks", {"Texture checks", "Texturprüfung"},
     {"Fast is right for this game. Slower steps only help against wrong textures.",
      "Schnell passt für dieses Spiel. Langsamer hilft nur gegen falsche Texturen."},
     &Tuning::texture_checks, kChecks},
    {Section::Performance, "exact_effects", {"Exact screen effects", "Exakte Bildeffekte"},
     {"Copies effects through the console's memory. Slow, only against picture errors.",
      "Kopiert Effekte durch den Konsolenspeicher. Langsam, nur gegen Bildfehler."},
     &Tuning::exact_effects, {}},
    {Section::Performance, "cpu_clock", {"Console processor", "Konsolen-Prozessor"},
     {"Over 100% helps where the original game slows down. Under 100% saves power but can stutter.",
      "Über 100 % hilft, wo das Original langsam wird. Unter 100 % spart Strom, kann aber ruckeln."},
     &Tuning::cpu_clock, {}, {50, 200, 10}},

    {Section::Sound, "volume", {"Volume", "Lautstärke"}, {}, &Tuning::volume, {}, {0, 100, 5}},

    {Section::Controller, "stick_deadzone", {"Stick dead zone", "Stick-Totzone"},
     {"Raise it if Sonic moves on his own.", "Erhöhen, falls Sonic von allein läuft."},
     &Tuning::stick_deadzone, {}, {0, 40, 1}},
    {Section::Controller, "stick_range", {"Stick sensitivity", "Stick-Empfindlichkeit"},
     {"Over 100% reaches full speed before the stick is all the way out.",
      "Über 100 % erreicht volles Tempo, bevor der Stick ganz ausgelenkt ist."},
     &Tuning::stick_range, {}, {70, 150, 5}},
    {Section::Controller, "trigger_threshold", {"Trigger point", "Auslösepunkt der Trigger"}, {},
     &Tuning::trigger_threshold, {}, {5, 95, 5}},
    {Section::Controller, "vibration", {"Vibration", "Vibration"}, {}, &Tuning::vibration, {}},

    {Section::Cheats, "cheat_boost", {"Endless boost", "Unendlich Boost"}, {}, &Tuning::cheat_boost, {}},
    {Section::Cheats, "cheat_super_sonic", {"Unlock Super Sonic", "Super Sonic freischalten"},
     {"Then switch Super Sonic on in the game's own options and collect 50 rings in a stage.",
      "Danach Super Sonic in den Optionen des Spiels einschalten und im Level 50 Ringe sammeln."},
     &Tuning::cheat_super_sonic, {}},
    {Section::Cheats, "cheat_invincible", {"Invincible", "Unverwundbar"}, {}, &Tuning::cheat_invincible, {}},
    {Section::Cheats, "cheat_rings", {"9999 rings", "9999 Ringe"}, {}, &Tuning::cheat_rings, {}},
    {Section::Cheats, "cheat_lives", {"Endless lives", "Unendlich Leben"}, {}, &Tuning::cheat_lives, {}},
    {Section::Cheats, "cheat_freeze_time", {"Stop the clock", "Zeit anhalten"}, {}, &Tuning::cheat_freeze_time, {}},
    {Section::Cheats, "cheat_moon_jump", {"Moon jump", "Mondsprung"},
     {"Hold jump to keep rising.", "Springen gedrückt halten, um weiter zu steigen."},
     &Tuning::cheat_moon_jump, {}},
    {Section::Cheats, "cheat_unlock_stages", {"Unlock all stages", "Alle Level freischalten"},
     {"Only while switched on. Your save file keeps its own progress.",
      "Nur solange eingeschaltet. Der Spielstand behält seinen eigenen Fortschritt."},
     &Tuning::cheat_unlock_stages, {}},
    {Section::Cheats, "game_speed", {"Game speed", "Spieltempo"}, {}, &Tuning::game_speed, {}, {50, 200, 10}},
};

constexpr ActionInfo kActions[] = {
    {Action::A, "a", {"Jump / confirm", "Springen / Bestätigen"}},
    {Action::B, "b", {"Boost / back", "Boost / Zurück"}},
    {Action::X, "x", {"Crouch / slide", "Ducken / Rutschen"}},
    {Action::Z, "z", {"Wisp / Super Sonic", "Wisp / Super Sonic"}},
    {Action::Y, "y", {"GameCube Y", "GameCube-Y"}},
    {Action::L, "l", {"GameCube L", "GameCube-L"}},
    {Action::R, "r", {"GameCube R", "GameCube-R"}},
    {Action::Start, "start", {"Start / Pause", "Start / Pause"}},
    {Action::StickUp, "stick_up", {"Move up", "Laufen hoch"}},
    {Action::StickDown, "stick_down", {"Move down", "Laufen runter"}},
    {Action::StickLeft, "stick_left", {"Move left", "Laufen links"}},
    {Action::StickRight, "stick_right", {"Move right", "Laufen rechts"}},
    {Action::CStickUp, "cstick_up", {"C-stick up", "C-Stick hoch"}},
    {Action::CStickDown, "cstick_down", {"C-stick down", "C-Stick runter"}},
    {Action::CStickLeft, "cstick_left", {"C-stick left", "C-Stick links"}},
    {Action::CStickRight, "cstick_right", {"C-stick right", "C-Stick rechts"}},
    {Action::PadUp, "pad_up", {"D-pad up", "Steuerkreuz hoch"}},
    {Action::PadDown, "pad_down", {"D-pad down", "Steuerkreuz runter"}},
    {Action::PadLeft, "pad_left", {"D-pad left", "Steuerkreuz links"}},
    {Action::PadRight, "pad_right", {"D-pad right", "Steuerkreuz rechts"}},
};
static_assert(std::size(kActions) == ActionCount);

constexpr Choice kControls[] = {
    {"Button S", {"A / bottom button", "A / untere Taste"}},
    {"Button E", {"B / right button", "B / rechte Taste"}},
    {"Button W", {"X / left button", "X / linke Taste"}},
    {"Button N", {"Y / top button", "Y / obere Taste"}},
    {"Shoulder L", {"L1", "L1"}},
    {"Shoulder R", {"R1", "R1"}},
    {"Trigger L", {"L2", "L2"}},
    {"Trigger R", {"R2", "R2"}},
    {"Thumb L", {"L3 (press left stick)", "L3 (linken Stick drücken)"}},
    {"Thumb R", {"R3 (press right stick)", "R3 (rechten Stick drücken)"}},
    {"Start", {"Menu", "Menü"}},
    {"Back", {"Options", "Optionen"}},
    {"Guide", {"Home", "Home"}},
    {"Misc 1", {"Extra button", "Zusatztaste"}},
    {"Paddle 1", {"Back button 1", "Rücktaste 1"}},
    {"Paddle 2", {"Back button 2", "Rücktaste 2"}},
    {"Paddle 3", {"Back button 3", "Rücktaste 3"}},
    {"Paddle 4", {"Back button 4", "Rücktaste 4"}},
    {"Pad N", {"D-pad up", "Steuerkreuz hoch"}},
    {"Pad S", {"D-pad down", "Steuerkreuz runter"}},
    {"Pad W", {"D-pad left", "Steuerkreuz links"}},
    {"Pad E", {"D-pad right", "Steuerkreuz rechts"}},
    {"Left Y+", {"Left stick up", "Linker Stick hoch"}},
    {"Left Y-", {"Left stick down", "Linker Stick runter"}},
    {"Left X-", {"Left stick left", "Linker Stick links"}},
    {"Left X+", {"Left stick right", "Linker Stick rechts"}},
    {"Right Y+", {"Right stick up", "Rechter Stick hoch"}},
    {"Right Y-", {"Right stick down", "Rechter Stick runter"}},
    {"Right X-", {"Right stick left", "Rechter Stick links"}},
    {"Right X+", {"Right stick right", "Rechter Stick rechts"}},
};
} // namespace

std::span<const Setting> Settings() { return kSettings; }
std::span<const ActionInfo> Actions() { return kActions; }

Text SectionTitle(Section section) {
  switch (section) {
  case Section::Picture:
    return {"Picture", "Bild"};
  case Section::Textures:
    return {"Textures", "Texturen"};
  case Section::Performance:
    return {"Performance", "Leistung"};
  case Section::Sound:
    return {"Sound", "Ton"};
  case Section::Controller:
    return {"Controller", "Controller"};
  case Section::Cheats:
    return {"Cheats", "Cheats"};
  }
  return {"", ""};
}

void BindControl(Bindings *bindings, Action action, std::string_view control) {
  std::string &target = (*bindings)[static_cast<std::size_t>(action)];
  if (target == control)
    return;
  if (!control.empty()) {
    const auto other = std::ranges::find(*bindings, control);
    if (other != bindings->end())
      *other = target;
  }
  target = control;
}

std::string ControlLabel(std::string_view control, bool use_german) {
  for (const Choice &known : kControls)
    if (control == known.value)
      return known.label.Get(use_german);
  if (control.empty())
    return use_german ? "nicht belegt" : "not set";
  return std::string(control);
}

bool ReadSetting(Tuning *tuning, std::string_view key, const std::string &value,
                 std::string *error) {
  if (key.starts_with("pad.")) {
    for (const ActionInfo &action : kActions) {
      if (key.substr(4) == action.key) {
        // Controls become part of an input expression, so keep out anything
        // that could end the quoted name.
        if (value.find_first_of("`\r\n") != std::string::npos)
          *error = std::string(key) + " is not a control name";
        else
          tuning->gamepad[static_cast<std::size_t>(action.action)] = value;
        return true;
      }
    }
    return false;
  }

  const auto setting =
      std::ranges::find(kSettings, key, [](const Setting &s) { return std::string_view(s.key); });
  if (setting == std::end(kSettings))
    return false;

  if (const auto *flag = std::get_if<bool Tuning::*>(&setting->member)) {
    if (value != "true" && value != "false")
      *error = std::string(key) + " must be true or false";
    else
      tuning->**flag = value == "true";
  } else if (const auto *number = std::get_if<int Tuning::*>(&setting->member)) {
    int parsed = 0;
    const auto [end, status] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (status != std::errc{} || end != value.data() + value.size() ||
        parsed < setting->range.minimum || parsed > setting->range.maximum)
      *error = std::string(key) + " must be between " + std::to_string(setting->range.minimum) +
               " and " + std::to_string(setting->range.maximum);
    else
      tuning->**number = parsed;
  } else {
    const auto member = std::get<std::string Tuning::*>(setting->member);
    const bool known = std::ranges::any_of(
        setting->choices, [&](const Choice &choice) { return value == choice.value; });
    if (!known)
      *error = std::string(key) + " has no option " + value;
    else
      tuning->*member = value;
  }
  return true;
}

std::string WriteSettings(const Tuning &tuning) {
  std::ostringstream out;
  Section section = Section::Picture;
  bool first = true;
  for (const Setting &setting : kSettings) {
    if (first || setting.section != section)
      out << "\n[" << SectionTitle(setting.section).english << "]\n";
    first = false;
    section = setting.section;
    out << setting.key << '=';
    if (const auto *flag = std::get_if<bool Tuning::*>(&setting.member))
      out << (tuning.**flag ? "true" : "false");
    else if (const auto *number = std::get_if<int Tuning::*>(&setting.member))
      out << tuning.**number;
    else
      out << tuning.*std::get<std::string Tuning::*>(setting.member);
    out << '\n';
  }
  out << "\n[Buttons]\n";
  for (const ActionInfo &action : kActions)
    out << "pad." << action.key << '='
        << tuning.gamepad[static_cast<std::size_t>(action.action)] << '\n';
  return out.str();
}
} // namespace moderngekko::frontend
