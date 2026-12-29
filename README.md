<img src="ios/icon.png" width="128" alt="">

# Colors Recompiled for Mac and iPhone

This fork of [ColorsRecomp](https://github.com/aleprime2007/ColorsRecomp) by
aleprime2007 runs **Sonic Colors** for the Wii natively on Macs with Apple silicon
and on iPhones and iPads. The code of the game is translated and compiled ahead of
time, so it needs no jailbreak and no just-in-time compilation. The rest runs on
**ModernGekko**, a runtime derived from Dolphin.

## Bring your own game

**This repository contains no part of the game**: no disc image, no code, pictures,
music or keys, and no download link for them. You need your own disc of the US
version (`SNCE8P`), and you build the app yourself from your own copy of it.

There are no finished apps to download here, on purpose. A finished app contains
the translated code of the game, which belongs to Sega. For the same reason, keep
the apps you build on your own devices and do not pass them on.

This is an unofficial project by fans. It is not affiliated
with, or endorsed by, Sega, Sonic Team or Nintendo. Sonic Colors and the names in it are
trademarks of their owners and are only used here to say which game this is for.

## Features

- Native apps for macOS 14 and iOS/iPadOS 17 or later, drawn with Metal
- 60 fps, up to and above the full resolution of the screen, with anti-aliasing
- Fills wide screens without stretching: you see more of the level instead
- Resolution that adapts by itself, to keep the speed when an iPhone gets warm
- Controllers over Bluetooth or USB-C, with a mapping for every button
- Texture packs, graphics mods and button prompts, as for Dolphin
- Settings for picture, camera, textures, performance, sound, controller and cheats

## Build it on a Mac

You need:

- a Mac with Apple silicon, about 15 GB of free space, and about half an hour of
  time, most of which the Mac works on its own
- [Xcode](https://apps.apple.com/app/xcode/id497799835), opened once so that it
  installs its tools
- CMake and Ninja, for example from [Homebrew](https://brew.sh):
  `brew install cmake ninja`
- your own copy of the disc, made with a Wii, and
  [Dolphin](https://dolphin-emu.org) to extract it

### Step 1: Get the source

```
git clone --recursive https://github.com/eskatore/ColorsRecomp
cd ColorsRecomp
```

### Step 2: Extract your disc

In Dolphin, right-click the game and choose Properties > Filesystem. Right-click
the data partition, extract the entire partition, and put everything from it into
a new folder `game` here. The game does not start if part of it is missing:

```
game/cert.bin  game/disc/  game/files/  game/sys/  game/ticket.bin  game/tmd.bin
```

### Step 3: Build the Mac app

```
tools/build_mac.sh --copy-game
```

This creates `dist/Colors Recompiled.app`. Its data is in
`~/.local/share/ColorsRecomp`: the extracted game in `Game`, textures in
`Load/Textures/SNCE8P`, and `config.ini`. `--copy-game` is only needed the first
time. Add `--textures DIR` to copy a texture pack too.

To update later, run `git pull --recurse-submodules` and then
`tools/build_mac.sh`.

## Put it on an iPhone or iPad

Build the Mac app first, then:

1. Add your Apple ID in Xcode under Settings > Accounts. A free one should do, but
   its apps stop working after 7 days and have to be installed again. This was only
   tested with a paid developer account.
2. Connect the device, trust the Mac, and turn on Settings > Privacy & Security >
   Developer Mode on the device.
3. Find your team ID. It is on
   [developer.apple.com](https://developer.apple.com/account) under Membership. With
   a free account, build any app for the device in Xcode once and take what
   follows `OU=` in the output of
   `security find-certificate -c "Apple Development" -p | openssl x509 -noout -subject`.
4. Find the identifier of the device with `xcrun devicectl list devices`.
5. Build and install:

```
tools/build_ios.sh --team TEAMID --install DEVICE --copy-game
```

`--copy-game` copies about 4 GB to the device and is only needed the first time.
`--textures DIR` copies a texture pack. If iOS does not open the app, allow it on
the device under Settings > General > VPN & Device Management.

You can use a picture of your own as the icon: save it as `ios/icon.local.png`,
1024 by 1024 pixels, before building.

## Graphics Mods, Textures and Input Prompts

Graphics mods, custom textures and dynamic input textures are enabled by
default. Everything lives in the user directory (`~/.local/share/ColorsRecomp` on
a Mac or Linux, `%APPDATA%\ColorsRecomp` on Windows, and
On My iPhone > Colors > user in the Files app):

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

The camera keeps the distance, height and view angle of the original, in 2D, in
3D and while boosting. A wide screen only adds more to see at the sides. The
original catches up with Sonic by a fixed amount per picture, which made it twice
as fast at 60 fps; that is corrected, so boosting leaves the camera behind as far
as it did at 30 fps. `closer_camera=true` instead moves the camera about an eighth
closer and halves how far the view widens while boosting.

The default controller mapping matches the button prompts of the game's
GameCube mode: jump on A, boost on X, crouch and slide on B, Wisps and Super
Sonic on Y. Connect controllers such as the MCON over Bluetooth first.

For Super Sonic, turn on the cheat, set SUPER SONIC to ON in the game's own
options (the satellite on the world map), collect 50 rings in a stage and press
Y. Cheats are off in network games. They are based on codes by
[Thomas83Lin](https://wiird.gamehacking.org/forum/index.php?topic=7122.0).

## Linux and Windows

See the [original project](https://github.com/aleprime2007/ColorsRecomp), which
develops those versions. This branch starts from its commit `e2ac0ef`, and only
the Mac and iOS versions are tested here.

## Known limits

- Only the US version of the game works.
- It was tested on one recent Mac and one recent iPhone, not on an iPad. Older
  devices may need a lower resolution in the settings.
- The first time an effect appears, a few frames can be late, see
  [Shader list](#shader-list).

## Details

### Building by hand
`tools/build_mac.sh` does this:

```
cmake -S vendor/dolphin/DolRecomp -B build-dolrecomp -DCMAKE_BUILD_TYPE=Release
cmake --build build-dolrecomp
build-dolrecomp/dolrecomp --cpu broadway --hooks src/module/hooks.txt game/sys/main.dol SNCE8P recompiled
cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build build-mac
tools/package_mac.sh
```

`src/module/hooks.txt` lists the places in the game where the project's own code
(cheats, the picture format, the camera) is called. The first three commands have
to be repeated after changing it.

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

## Licence and credits

GPL-3.0, see [LICENSE](LICENSE). [PROVENANCE.md](PROVENANCE.md) says where each
part comes from. Based on the work of:

- [aleprime2007/ColorsRecomp](https://github.com/aleprime2007/ColorsRecomp), the
  recompilation of the game that this is a fork of
- [ModernGekko and DolRecomp](https://github.com/ExpansionPak) by ExpansionPak and
  [RecompCore](https://github.com/aharonahdoot/RecompCore) by aharonahdoot
- [Dolphin](https://github.com/dolphin-emu/dolphin) and its contributors
- Thomas83Lin, whose codes the cheats follow

Much of the Mac and iOS version was written with the help of Claude.
