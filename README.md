![Sonic Colors Recompiled Logo](resources/logo.png)

---

Sonic Colors Recompiled is a project that aims to port the original **Sonic Colors** from the Nintendo Wii to PC. It runs the game on **ModernGekko**, a Dolphin-derived runtime for static recompilations.


## Main Features

- **Support for 4K**
- **60 FPS**
- **Widescreen Support (Extremely Experimental)**
- **Graphics Mods and Custom Texture Loading**
- **Dynamic Input Textures (controller button prompts)**
- **Anti-Aliasing (MSAA and supersampled AA)**
- **Native macOS and iPhone/iPad apps for Apple Silicon**
- **Settings for picture, textures, performance, sound, controller mapping and cheats**


## Graphics Mods, Textures and Input Prompts

Graphics mods, custom textures and dynamic input textures are enabled by
default. Everything lives in the user directory (`%APPDATA%\ColorsRecomp` on
Windows, `~/.local/share/ColorsRecomp` on Linux):

| Path | Contents |
| --- | --- |
| `Load/GraphicMods/` | Graphics mods (Dolphin graphics mod JSON files, searched recursively) |
| `Load/Textures/` | Custom/HD textures for Sonic Colors (searched recursively) |
| `Load/DynamicInputTextures/` | Dolphin dynamic input texture packs (button prompts, searched recursively) |

The game-ID subfolder (`Load/Textures/SNCE8P/`, `Load/GraphicMods/SNCE8P/`,
`Load/DynamicInputTextures/SNCE8P/`) is optional: assets can be placed directly
in the directories above, and the legacy subfolder layout still loads.

Dynamic input textures are expanded at boot into `Load/Textures/<generated
folder name>/`, so the same `custom_textures` switch controls both.

Texture names are derived from the game's own hashes, so packs built for other
games (for example Sonic Generations) do not match Sonic Colors. Use a
Colors-specific pack, or dump and upscale this game's textures.

Both features can be turned off in `config.ini` under `[Video]`, or with the
runner flags:

| Config key | Runner flags |
| --- | --- |
| `graphics_mods` | `--graphics-mods` / `--no-graphics-mods` |
| `custom_textures` | `--custom-textures` / `--no-custom-textures` |

The launcher exposes the same settings as checkboxes.

Anti-aliasing is set with `anti_aliasing` under `[Video]` (`None`,
`MSAAx2/4/8` or `SSAAx2/4/8`, default `None`), the launcher's Anti-aliasing
dropdown, or `--anti-aliasing <mode>`. `MSAAxN` uses multisampling and
`SSAAxN` uses supersampling at Nx.

## Settings

Open the settings with **⌘,** in the running game on a Mac, in the launcher, or
with the gear button on the iPhone. They are stored in `config.ini`:

| Section | What it holds |
| --- | --- |
| Picture | resolution, picture format, camera, anti-aliasing, scaling, brightness, contrast, saturation |
| Textures | texture pack, compression, preloading, texture size, filtering |
| Performance | shader compilation, display sync, CPU clock, texture checks, exact effects |
| Sound | volume |
| Controller | mapping of every button and stick direction, dead zone, vibration |
| Cheats | boost, rings, lives, invincibility, time, moon jump, all stages, Super Sonic, game speed |

`aspect_ratio=Fill` shows more of the level on a wide screen. Every camera is
drawn with the exact shape of the picture, so nothing is stretched, and the game
is told about it too, so objects appear at the real edge of the picture.

`closer_camera=true` moves the camera of the stages about an eighth closer to
Sonic and halves how far the view widens while boosting. The camera moves instead
of zooming in, so the scenery keeps its size. `false` is the original camera.

The default controller mapping matches the button prompts of the game's
GameCube mode: jump on A, boost on X, crouch and slide on B, Wisps and Super
Sonic on Y. Connect controllers such as the MCON over Bluetooth first.

For Super Sonic, turn on the cheat, set SUPER SONIC to ON in the game's own
options (the satellite on the world map), collect 50 rings in a stage and press
Y. Cheats are off in network games. They are based on codes by
[Thomas83Lin](https://wiird.gamehacking.org/forum/index.php?topic=7122.0).

## Building

**NOTE 1:** To correctly build the project you need to get your original copy of Sonic Colors (SNCE8P) and extract its content into the `game` directory.

**NOTE 2:** This project was built to work on Linux based OS. However, it's possible to build on Windows using Windows Subsystem for Linux (WSL).

### Step 0: Install Dependencies
- Debian:
`sudo apt update && sudo apt install git python cmake ninja-build`
- Fedora:
`sudo dnf install git python cmake ninja-build`
- Arch Linux:
`sudo pacman -S git python cmake ninja`

### Step 1: Clone the Repository
```
git clone --recursive https://github.com/aleprime2007/ColorsRecomp
cd ColorsRecomp
```

If you already cloned without submodules, initialize them:
```
git submodule update --init --recursive
git -C vendor/dolphin submodule update --init --recursive
```

The runtime sources are part of this repository; `vendor/dolphin` is the
Dolphin/RecompCore checkout that supplies the chassis, GXRuntime and the
module template.

### Step 2: Recompile `game/sys/main.dol`
The `recompiled/` tree is generated output and is not tracked by Git. Recreate it (or refresh it after changing the game or DolRecomp) with the bundled DolRecomp:

```
cd vendor/dolphin/DolRecomp
cmake -S . -B build
cmake --build build
build/dolrecomp --cpu broadway --hooks ../../../src/module/hooks.txt ../../../game/sys/main.dol SNCE8P ../../../recompiled
cd ../../..
```

`src/module/hooks.txt` lists the places in the game where the project's own code
(cheats, the picture format) is called. Recreate `recompiled/` after changing it.

The build expects `recompiled/generated/generated.h`, `generated_smc.txt` and `chunks/*.c`.

### Step 3: Build
```
cmake -S . -B build -G Ninja
cmake --build build -j
```

This builds two things with bounded inner parallelism (so an unbounded `-j`
does not OOM the machine):

- **ModernGekko** in `build/moderngekko-build/` (the runner and its runtime),
- the per-game static-recomp module `gSNCE8P_recomp.so` in
  `build/module-build/`, copied next to the runner and into `build/modules/`.

### Step 4: Run
```
tools/run_moderngekko.sh
```

or use the CMake target:

```
cmake --build build --target run-colors
```

Press **Alt+Enter** to toggle fullscreen and **Esc** to quit. The launcher's
"Start in fullscreen" checkbox (or `fullscreen=true` in `config.ini`) opens the
game fullscreen directly.

Environment overrides for the runner script:

| Variable | Default | Meaning |
| --- | --- | --- |
| `MODERNGEKKO_VIDEO` | `Vulkan` | Graphics backend (`OGL`, `Null`, ...) |
| `MODERNGEKKO_GAME` | `./game` | Extracted game root |
| `MODERNGEKKO_USER` | `build/ColorsRecomp-user` | ColorsRecomp user directory |
| `MODERNGEKKO_MODULE` | auto | Explicit `g*_recomp.so` path |
| `MODERNGEKKO_EXTRA` | empty | Extra runner arguments |

### macOS app
Build as in step 3 with `build-mac` as the build directory, then:

```
tools/package_mac.sh --copy-game --textures DIR
```

`--copy-game` and `--textures` are only needed the first time. This creates `dist/Sonic Colors.app`. Its data is in `~/.local/share/ColorsRecomp`:
the extracted game in `Game`, textures in `Load/Textures/SNCE8P`, and `config.ini`.

### iPhone and iPad app
Needs Xcode, an Apple developer team and the macOS build above:

```
tools/build_ios.sh --team TEAMID --install DEVICE --copy-game --textures DIR
```

`--copy-game` and `--textures` are only needed the first time. The app needs no
just-in-time compilation, because the game code is compiled ahead of time.

### Profile
`src/module/SNCE8P.profdata` tells the compiler which game code runs often.
`tools/record_profile.sh` records it again while you play.

### Shader list
The first time an effect appears, its shader has to be compiled, which can cost a
few frames. The game remembers every effect in `Cache/SNCE8P.uidcache` in its data
folder (`Documents/user` on the iPhone) and compiles them all at the next start.
The list works on every device. If you have played the game in Dolphin, you can
copy the file of the same name from Dolphin's `Cache` folder, so that even the
first visit to a stage is smooth. The list must come from a Dolphin version that
uses the same format; otherwise it is ignored and started again.

### Batched dispatch

The module runs several guest blocks per ModernGekko dispatch to amortise the
chassis' per-block verification, timing and exception polling. Batches stop
early at every boundary the chassis must observe: guest exceptions, MMU/MMIO
accesses, instruction fallbacks, cache operations and handled HLE calls.

| Variable | Default | Meaning |
| --- | --- | --- |
| `COLORS_BATCH_DISPATCH` | on | Set to `0` for exact one-block-per-dispatch behaviour |
| `COLORS_BATCH_CYCLES` | `64` | Stop a batch after roughly this many guest cycles |
| `COLORS_BATCH_BLOCKS` | `64` | Hard cap on blocks per dispatch |

Batching is disabled automatically for REL modules, dispatch tracing
(`STATICRECOMP_TRACE_FILE`), dispatch sampling
(`STATICRECOMP_DISPATCH_SAMPLES`) and lockstep verification
(`STATICRECOMP_LOCKSTEP`), which all assume one block per dispatch.
