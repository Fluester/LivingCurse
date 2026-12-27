$ErrorActionPreference = "Stop"

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir = Join-Path $Root "dist"
$PortableDir = Join-Path $DistDir "LivingCurse"
$ModDir = Join-Path $PortableDir "LivingCurse"
$CfgDir = Join-Path $ModDir "config"

Write-Host "[package] Building Release (LivingCurse.Hook.dll + dinput8.dll)..."
& (Join-Path $Root "scripts\build_test.ps1") -Config Release

$LoaderDll = Join-Path $Root "build\Release\dinput8.dll"
$HookDll = Join-Path $Root "build\Release\LivingCurse.Hook.dll"
if (-not (Test-Path $LoaderDll)) { throw "Missing $LoaderDll" }
if (-not (Test-Path $HookDll)) { throw "Missing $HookDll" }

Write-Host "[package] Assembling portable package in $PortableDir..."
if (Test-Path $DistDir) { Remove-Item $DistDir -Recurse -Force }
New-Item -ItemType Directory -Path $CfgDir -Force | Out-Null

Copy-Item $LoaderDll (Join-Path $PortableDir "dinput8.dll") -Force
Copy-Item $HookDll (Join-Path $ModDir "LivingCurse.Hook.dll") -Force

$CleanIni = @"
[General]
language = en
preset = Nightmare
enable_test_ipc = false

[Modules]
adaptive_ai_level_a = true
adaptive_ai_level_b_lua = false
nemesis_system = true
ai_director = true
eclipse_events = true
blood_bond = true
anti_cheese = true
affixes = true
gear_rework = true
stat_scaling_overhaul = true
enemy_scaling = true
audio_cues = true
boss_adaptation_banner = true

[Tuning]
adaptation_speed = 1.50
decay_rate = 0.60
max_elem_resist_cap = 0.50
max_phys_resist_cap = 0.30
heat_gain_rate = 1.40
audio_volume = 0.60
relax_runpast_after_boss_attempt = false
"@
Set-Content -Path (Join-Path $CfgDir "living_curse.ini") -Value $CleanIni -Encoding UTF8

$Readme = @"
Living Curse BETA v1.0.0 (Test Build) - Dark Souls III (PC x64, Offline)

Gameplay overhaul for Dark Souls III 1.15.2.0 (offline only).
No menus, hotkeys, or external Visual C++ Redistributable are required (static
/MT build); all systems run automatically in combat.

[TEST BUILD WARNING]
This is an early test build. Expect bugs, balance quirks, and
possible crashes. Back up your saves in %APPDATA%\DarkSoulsIII before playing.
Use strictly offline. If you encounter an issue or crash, please attach
Game\LivingCurse\logs\living_curse.jsonl and any .dmp/.txt files from that
folder when reporting it.

Included systems:
- Single tuned AI Director scaling smoothly from 0% Heat (high-intensity baseline)
  to 100% Heat (~2x over 0% Heat), with player power compensation across early,
  mid, and late game plus NG+ (ClearCount) awareness for NG+1 through NG+7.
- Three Eclipse events (Blood Moon, Unstable Ash, Shadow Hunt) shown on native
  stamina-bar icons, Blood Bond, run-past chase pressure, and Boss Phase Surge
  below 50% HP.
- Adaptive enemies and bosses tracking rolls, parries, shields, backstabs,
  Estus healing, all four spell schools, and throwables in per-character SQLite
  storage (Unicode path safe with automatic corrupt-DB recovery).
- Bloodsworn enemies (Ranks 1-5) with unscaled-base HP scaling, anti-stunlock
  Crimson Poise Surge, Crimson Flasks (18s cooldown), Spellblade elemental
  surges, cross-zone hunts, rival infighting, dynamic zone-tier soul rewards,
  and 9 build-aware kill buffs.
- Ten enemy affixes across regular mobs, elites, Bloodsworns, and named bosses.
  Vampiric is restricted to elites and Bloodsworns; Volatile never rolls on bosses.
- 100% equippable gear and stat overhaul in RAM: all weapons (physical,
  elemental, bows/crossbows, catalysts, whips, fists, torches), all Small/Medium/
  Greatshields, all armor (+3%/+5%/+7% Max HP), all equippable rings, high-impact
  CalcCorrectGraph + StatMastery scaling (END Max Stamina %, VIT Equip Load %),
  and percentage Estus (35%-75% HP) / Ashen Estus (40%-80% FP), with appended
  [Living Curse] in-game tooltips.
- Native-style lower-center banners and red-invader overhead nameplates.

Usage:
  Launch DarkSoulsIII.exe directly in offline mode.

Uninstall:
  Run LivingCurse\uninst\unins000.exe or remove via Windows Apps & Features.
  Any backed-up third-party dinput8.dll is restored automatically.
  Game archives and save files are not modified.
"@
Set-Content -Path (Join-Path $ModDir "README.txt") -Value $Readme -Encoding UTF8

# Locate Inno Setup 6 compiler
$IsccCandidates = @(
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
$Iscc = $null
foreach ($cand in $IsccCandidates) {
    if (Test-Path $cand) { $Iscc = $cand; break }
}
if (-not $Iscc) {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Iscc = $cmd.Source }
}
if (-not $Iscc) {
    throw "ISCC.exe (Inno Setup 6) not found. Install via: winget install -e --id JRSoftware.InnoSetup"
}

Write-Host "[package] Compiling installer with $Iscc..."
$IssPath = Join-Path $Root "installer\installer.iss"
& $Iscc $IssPath
if ($LASTEXITCODE -ne 0) {
    throw "ISCC failed with exit code $LASTEXITCODE"
}

$SetupExe = Join-Path $DistDir "LivingCurse_Setup.exe"
if (-not (Test-Path $SetupExe)) {
    throw "Expected output installer missing: $SetupExe"
}

$info = Get-Item $SetupExe
Write-Host "[package] SUCCESS: $($info.FullName) ($([math]::Round($info.Length / 1MB, 2)) MB)"
