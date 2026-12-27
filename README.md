# Living Curse BETA (v1.0.0 — Test Build)

Gameplay overhaul mod for Dark Souls III (PC x64, version 1.15.2.0, **offline only**).
Implemented in C++20 as a standalone `dinput8.dll` proxy loader and runtime DLL with RAM param/FMG patching and DX11 overhead/banner rendering. No custom models, Havok edits, archive repacking, or external Visual C++ Redistributable required (static `/MT` build).

**[Download on Nexus Mods](https://www.nexusmods.com/darksouls3/mods/2523)**

> **TEST BUILD WARNING:** This is an early test build. Expect bugs, balance quirks, and possible crashes. Back up your saves in `%APPDATA%\DarkSoulsIII` before playing, use strictly offline, and attach `Game\LivingCurse\logs\living_curse.jsonl` plus any `.dmp`/`.txt` crash reports when reporting issues.

## Offline Warning

Use this mod strictly offline. Do not launch Dark Souls III with online matchmaking enabled while `dinput8.dll` and `LivingCurse.Hook.dll` are installed.

## What It Changes

- **Single Tuned AI Director:** Cohesive difficulty curve from `0% Heat` (high-intensity baseline pacing) up to `100% Heat` (~2.0x scaling over `0% Heat`), compensating for player stats and equipped gear so early, mid-game, and late-game builds stay consistently challenging. Includes **NG+ (`ClearCount`) awareness** so NG+1 through NG+7 scale smoothly on top of native game scaling without runaway one-shots.
- **Eclipse Events & Boss Phase Surge:** Zone Heat (0%–100%) drives enemy aggression, Blood Bond on nearby allies, anti-cheese run-past chase pressure, bonus souls, and three Eclipse events (`Blood Moon`, `Unstable Ash`, `Shadow Hunt`) surfaced via native status icons below the stamina bar. Named bosses trigger a Phase Surge below 50% HP.
- **Adaptive Combat AI:** Tracks player habits per boss and globally using per-character SQLite persistence (panic rolls, roll directions, shield turtling, parry spam, backstab fishing, Estus healing, all four spell schools, and throwables). Safe zones (Firelink Shrine interior, cutscenes, loading fades, dialogue, bonfire menus) pause combat logic, and friendly NPCs are strictly excluded by team type.
- **Bloodsworn Enemies (Nemesis System):** Non-boss killers are promoted to named Bloodsworn (Ranks 1–5) with unscaled-base HP scaling, anti-stunlock **Crimson Poise Surge**, interruptible Crimson Flasks (18s cooldown), Spellblade elemental surges, cross-zone pursuit, rival infighting, dynamic zone-tier soul rewards, and 9 build-aware kill buffs. Stored per character with automatic corruption recovery and full Unicode path support.
- **Enemy Affixes:** Ten affixes (`Vampiric`, `Enraged`, `Elemental`, `Guard-Breaker`, `Volatile`, `Bloodletter`, `Frostbound`, `Ironclad`, `Relentless`, `Siphoning`) distributed across regular mobs, elites, Bloodsworns, and named bosses. `Vampiric` is restricted to elites and Bloodsworns; `Volatile` is excluded from bosses.
- **100% Equippable Gear & Stat Overhaul:** Patches `SoloParamRepository` in memory across **all** equippable player gear:
  - **Weapons:** Physical, elemental/split-damage, bows/greatbows/crossbows, catalysts (staves/chimes/talismans/flames), whips, fists/claws, and torches.
  - **Shields:** All Small, Medium, and Greatshields (improved stability, physical/elemental guard cuts, and bash power).
  - **Armor:** Every equippable head/chest/hands/legs piece classified into Light (`+3%` Max HP), Medium (`+5%` Max HP), or Heavy (`+7%` Max HP) with absorption/poise/resist buffs.
  - **Rings:** All equippable rings (20 signature reworked families plus universal category upgrades for stat, spell, stoneplate, resistance, and combat/utility rings).
  - **Stats & Estus:** High-impact `CalcCorrectGraph` + `StatMastery` scaling (including END Max Stamina `%` and VIT Equip Load `%`), plus percentage-based Estus (`35%–75%` Max HP) and Ashen Estus (`40%–80%` Max FP).
  - **In-Game Tooltips:** Clones `MsgRepository` FMG buffers in RAM to append `[Living Curse]` summaries directly to weapon, shield, armor, and ring descriptions.
- **Native-Style UI:** Zero menus, hotkeys, or corner widgets. Bloodsworn/elite labels render as borderless overhead text projected with the live camera matrix, and major events appear in a queued lower-center banner.

## Installation

1. Run `LivingCurse_Setup.exe` (built into `dist\`). No Visual C++ Redistributable download is needed.
2. Select your Dark Souls III `Game` directory containing `DarkSoulsIII.exe`.
3. Launch `DarkSoulsIII.exe` offline.

Any existing third-party `dinput8.dll` is backed up to `LivingCurse\dinput8.dll.orig_backup` and restored on uninstall. To uninstall, run `LivingCurse\uninst\unins000.exe` or remove it from Windows Apps & Features. Player saves and game archives are never modified.

## Building From Source

Requirements: Windows x64, MSVC Build Tools (C++20), CMake 3.24+, Ninja, Git. Dependencies (`nlohmann/json`, `spdlog`, `Catch2`, `mINI`, `Dear ImGui`, `MinHook`, `SQLite3`) are fetched automatically by CMake `FetchContent`.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build_test.ps1 -Config Release
```

To package the installer (requires Inno Setup 6):

```powershell
powershell -ExecutionPolicy Bypass -File scripts\package_release.ps1
```

## Architecture

- `src/core` (`LivingCurse.Core`): Pure C++20 gameplay logic, profiling, SQLite storage, FMG rebuilder, camera projection, and configuration. Unit-tested with Catch2 without launching the game.
- `src/hook` (`LivingCurse.Hook.dll`): Thin runtime adapter for AOB scanning, memory reads/writes, `SoloParamRepository`/`MsgRepository` RAM patching, DX11 overlay rendering, and crash minidumps.
- `src/loader` (`dinput8.dll`): Minimal DirectInput8 proxy forwarder that loads `LivingCurse\LivingCurse.Hook.dll`.
- `tests`: Catch2 test suite for `LivingCurse.Core`.
