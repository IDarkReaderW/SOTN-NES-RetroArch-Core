# 🦇 SOTN NES — RetroArch Core

Play the NES port of **Castlevania: Symphony of the Night** in **RetroArch**.

This is an unofficial core based on FCEUX, with support for the port’s custom Mapper 666. Published with the approval of the port’s author.

## ⬇️ [Download the latest release](../../releases/latest)

| System | File | Status |
|---|---|---|
| Windows 64-bit | `SOTN-core-Windows-64bit.zip` | ✅ Tested |
| Windows 32-bit | `SOTN-core-Windows-32bit.zip` | ⚠️ Untested |
| Android 64-bit (most devices) | `SOTN-core-Android-64bit.zip` | ✅ Tested |
| Android 32-bit | `SOTN-core-Android-32bit.zip` | ⚠️ Untested |
| Linux x86_64 | `SOTN-core-Linux-x86_64.zip` | ⚠️ Untested |

## 🎮 Installation

1. Download the **Enhanced ROM** from the [port’s website](https://sotn.thefirstboss.com).
2. Download and extract the ZIP for your system.
3. In RetroArch: **Load Core → Install or Restore a Core**, then select the core file.
4. **Load Core →** select the installed core.
5. **Load Content →** open the ROM.

**Optional:** to show the full core name, copy `fceux_m666_libretro.info` into your *Core Info* folder.

## ✨ Features

- NES and SNES controller types, with turbo buttons
- Overscan, aspect ratio and custom palettes (`system/m666.pal`)
- Overclocking and sprite limit removal
- Audio mixer, low-pass filter and simulated stereo
- Save states and standard `.srm` save files

This core is made for this game. For other NES games, use Mesen or FCEUmm.

## ❓ Troubleshooting

- **“Failed to open libretro core” on Android:** you probably installed the wrong 32/64-bit version.
- **Game not loading on Android:** open the ROM through a regular folder path, not a `saf://` location.

## 📜 Credits and license

- Game port and Mapper 666: the port’s author ([website](https://sotn.thefirstboss.com))
- Emulator: [FCEUX](https://github.com/TASEmulators/fceux)
- libretro layer: made with the help of Claude (AI)

Licensed under **GPL-2.0**. This project does not include the game and is not affiliated with Konami.
