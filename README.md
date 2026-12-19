# Custom4Saber
Custom songs for Beat Saber on a jailbroken PS4, downloaded from [BeatSaver](https://beatsaver.com) by an app on the console's home screen.

## Info:
[![Version](https://img.shields.io/badge/Version-1.00-grey.svg?labelColor=white)](https://github.com/Mateusz-Dera/Custom4Saber/blob/main/README.md)
![Firmware](https://img.shields.io/badge/Firmware-13.52-grey.svg?labelColor=white)
![Beat Saber](https://img.shields.io/badge/Beat%20Saber-2.00-grey.svg?labelColor=white)

[![PlayStation 4](https://img.shields.io/badge/PlayStation%204-003791?logo=playstation4&logoColor=fff)](#)
[![GoldHEN](https://img.shields.io/badge/GoldHEN-D4AF37?logoColor=000)](#)
[![C](https://img.shields.io/badge/C-00599C?logo=c&logoColor=fff)](#)
[![C++](https://img.shields.io/badge/C++-00599C?logo=cplusplus&logoColor=fff)](#)
[![CMake](https://img.shields.io/badge/CMake-064F8C?logo=cmake&logoColor=fff)](#)

> [!Important]
> Everything was tested on a <b>PS4 Pro</b> only.<br>
> Maps with mods or with a large number of objects may not work correctly on weaker models.<br>
> This is an unofficial fan project. It is not affiliated with, endorsed by or sponsored by Beat Games, Meta or Sony.<br>
> The repository contains <b>no game files and no songs</b>. You need your own copy of the game. Songs are downloaded from BeatSaver when you ask for them.

> [!Note]
> The code of this project was written with the help of <b>Claude</b> (Anthropic).

### Test platform:
|Name|Info|
|:---|:---|
|Console|PlayStation 4 Pro|
|Firmware|13.52|
|Jailbreak|GoldHEN|
|Game|Beat Saber 2.00|

### What it does:
- Searches BeatSaver from an app on the home screen.
- Shows cover, tags and details of a song and plays a preview.
- Downloads songs and installs them into <b>/data/BeatSaberCustomSongs/CustomLevels/</b>.
- Makes Beat Saber list and play the installed songs.

> [!Note]
> Does not change the original songs or the save file.

### Maps that use PC mods:
Many maps on BeatSaver are made for mods of the PC game. Those mods do not exist on PS4; the plugin has its own code for what they do.

> [!Warning]
> Support for these mods is <b>experimental</b>. A map can look different than on PC or not play correctly.

|Mod|Additional information|
|:---|:---|
|[Mapping Extensions](https://github.com/Kylemc1413/MappingExtensions)|1. Notes and walls outside the 4×3 grid, free cut angles.|
|[Heck](https://github.com/Aeroluna/Heck)|<b>Noodle Extensions:</b><br> 1. Free positions, rotations and sizes, fake and uninteractable objects, own speed per object.<br> 2. Animations: per object, tracks, path animations, parent tracks, player track.<br> 3. Arcs and chains.<br> 4. Wall dissolve is only shown or hidden, not faded.<br> <b>Chroma:</b><br> 1. Colours of notes, walls, bombs and lights, light IDs.<br> 2. Environment changes: move, hide and duplicate objects, own shapes and materials, fog and tube light components.<br> 3. Shaders other than the supported ones fall back to <b>Standard</b>.|

> [!Note]
> The plugin log is off by default. To turn it on, create an empty file <b>/data/BeatSaberCustomSongs/log</b> and restart the game; the log is then written to <b>/data/BeatSaberCustomSongs/custom4saber.log</b>.

## Build:

> [!Note]
> The build also needs <b>clang</b>, <b>lld</b>, <b>llvm-ar</b>, <b>make</b> and <b>CMake 3.20</b> or newer.<br>
> The package lands in <b>platform/ps4/app/build/</b>. The game plugin is inside the package.

1\. Install the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) and the [GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) on a Linux PC, set the variables to the folders where you put them and build the SDK.
```bash
export OO_PS4_TOOLCHAIN=/path/to/PS4Toolchain
export GOLDHEN_SDK=/path/to/GoldHEN_Plugins_SDK
make -C "$GOLDHEN_SDK"
```

2\. Clone repository.
```bash
git clone https://github.com/Mateusz-Dera/Custom4Saber.git
```

3\. Build the game plugin.
```bash
cd Custom4Saber/platform/ps4/plugin
make
```

4\. Build the home-screen app.
```bash
cd ../app
make
```

> [!Note]
> The package tool of the toolchain needs <b>OpenSSL 1.1</b>. Without it step 4 stops with <b>No usable version of libssl was found</b>.<br>
> If the package manager of your system has <b>OpenSSL 1.1</b> (for example <b>libssl1.1</b> or <b>openssl1.1</b>), install it and run <b>make</b> again.<br>
> If it does not, unpack such a package by hand into a folder of its own, create a file <b>pkgtool.sh</b> with the content below, make it executable and run <b>make PKGTOOL=/path/to/pkgtool.sh</b>.
> ```bash
> #!/bin/sh
> LD_LIBRARY_PATH=/path/to/libssl1.1/usr/lib/x86_64-linux-gnu exec "$OO_PS4_TOOLCHAIN/bin/linux/PkgTool.Core" "$@"
> ```
> <b>LD_LIBRARY_PATH</b> must point to the folder that holds <b>libssl.so.1.1</b>; its place inside the unpacked package depends on the distribution.

## Installation:

> [!Important]
> Needs firmware <b>13.52</b> and Beat Saber <b>2.00</b>. The plugin uses addresses inside this game version; with another version it may not work.

1\. Copy the built package to the main folder of a USB drive (exFAT or FAT32), plug the drive into the console and install the package: <b>Settings > GoldHEN > Package Installer</b>.

2\. Start <b>Custom4Saber</b> from the home screen.

3\. Download songs, then start Beat Saber.

## Third-party components:
|Name|Version|License|License file|
|:---|:---|:---|:---|
|[nlohmann/json](https://github.com/nlohmann/json)|3.11.3|MIT|`third_party/json/LICENSE.MIT`|
|[miniz](https://github.com/richgel999/miniz)|3.0.2|MIT|`third_party/miniz/LICENSE`|
|[stb_image](https://github.com/nothings/stb)|2.34|MIT or public domain|`third_party/stb/LICENSE`|
|[minimp3](https://github.com/lieff/minimp3)|master, 2021|CC0 1.0|`third_party/minimp3/LICENSE`|
|Noto Sans, Noto Sans Symbols, Symbols 2, Math|2.015, 2.003, 2.008, 3.000|SIL Open Font License 1.1|`third_party/noto/LICENSE`|
|Noto Emoji|3.002|SIL Open Font License 1.1|`third_party/noto/LICENSE-NotoEmoji`|
|Noto Sans CJK JP|2.004|SIL Open Font License 1.1|`third_party/noto-cjk/LICENSE`|
|[Heck](https://github.com/Aeroluna/Heck): light ID tables of Chroma; the plugin follows the behaviour of Noodle Extensions and Chroma|-|MIT|`third_party/heck/LICENSE`|
|[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) (runtime files in the package)|-|GPL-3.0|[LICENSE](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/master/LICENSE)|
|[GoldHEN Plugins SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) (linked into the plugin)|-|MIT|[LICENSE](https://github.com/GoldHEN/GoldHEN_Plugins_SDK/blob/main/LICENSE)|
