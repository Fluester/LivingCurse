; Living Curse - Dark Souls III Mod Installer (Inno Setup 6)
#define MyAppName "Living Curse (Dark Souls III)"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "Living Curse"

[Setup]
AppId={{8F6D3C42-4B7A-4F8B-9E12-7D3A1F0C5E29}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={code:GetDefaultGameDir}
DirExistsWarning=no
AppendDefaultDirName=no
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallFilesDir={app}\LivingCurse\uninst
OutputDir=..\dist
OutputBaseFilename=LivingCurse_Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
english.GameExeMissing=DarkSoulsIII.exe was not found in the selected folder.%n%nPlease select the Game folder of your Dark Souls III installation (e.g., ...\DARK SOULS III\Game).
english.DesktopTask=Create Desktop shortcut ("Dark Souls III - Living Curse")
english.ShortcutName=Dark Souls III - Living Curse
english.BackupMsg=Existing third-party dinput8.dll backed up to LivingCurse\dinput8.dll.orig_backup

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopTask}"; Flags: unchecked

[Files]
Source: "..\dist\LivingCurse\dinput8.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\dist\LivingCurse\LivingCurse\LivingCurse.Hook.dll"; DestDir: "{app}\LivingCurse"; Flags: ignoreversion
Source: "..\dist\LivingCurse\LivingCurse\config\living_curse.ini"; DestDir: "{app}\LivingCurse\config"; Flags: ignoreversion
Source: "..\dist\LivingCurse\LivingCurse\README.txt"; DestDir: "{app}\LivingCurse"; Flags: ignoreversion

[Icons]
Name: "{userdesktop}\{cm:ShortcutName}"; Filename: "{app}\DarkSoulsIII.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[UninstallDelete]
Type: filesandordirs; Name: "{app}\LivingCurse\logs"
Type: filesandordirs; Name: "{app}\LivingCurse\runtime"
Type: filesandordirs; Name: "{app}\LivingCurse\config"
Type: files; Name: "{app}\LivingCurse\README.txt"

[Code]
function GetDefaultGameDir(Param: string): string;
begin
  if FileExists('C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS III\Game\DarkSoulsIII.exe') then
    Result := 'C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS III\Game'
  else if FileExists('D:\SteamLibrary\steamapps\common\DARK SOULS III\Game\DarkSoulsIII.exe') then
    Result := 'D:\SteamLibrary\steamapps\common\DARK SOULS III\Game'
  else
    Result := 'C:\Program Files (x86)\Steam\steamapps\common\DARK SOULS III\Game';
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    if not FileExists(ExpandConstant('{app}\DarkSoulsIII.exe')) then
    begin
      MsgBox(ExpandConstant('{cm:GameExeMissing}'), mbError, MB_OK);
      Result := False;
    end;
  end;
end;

// Binary-safe ASCII marker scan (PE DLLs contain null bytes before .rdata markers).
function FileContainsAsciiMarker(const FileName: string; const Marker: AnsiString): Boolean;
var
  Buf: AnsiString;
  I, J, BufLen, MatchLen: Integer;
  Matched: Boolean;
begin
  Result := False;
  MatchLen := Length(Marker);
  if (MatchLen = 0) or (not FileExists(FileName)) then
    Exit;

  if not LoadStringFromFile(FileName, Buf) then
    Exit;

  BufLen := Length(Buf);
  for I := 1 to BufLen - MatchLen + 1 do
  begin
    if Buf[I] = Marker[1] then
    begin
      Matched := True;
      for J := 2 to MatchLen do
      begin
        if Buf[I + J - 1] <> Marker[J] then
        begin
          Matched := False;
          Break;
        end;
      end;
      if Matched then
      begin
        Result := True;
        Exit;
      end;
    end;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  TargetDinput, BackupDinput, IniPath: string;
  IniContent: string;
begin
  if CurStep = ssInstall then
  begin
    TargetDinput := ExpandConstant('{app}\dinput8.dll');
    BackupDinput := ExpandConstant('{app}\LivingCurse\dinput8.dll.orig_backup');
    if FileExists(TargetDinput) and (not FileContainsAsciiMarker(TargetDinput, 'LIVING_CURSE_DINPUT8_PROXY')) then
    begin
      ForceDirectories(ExpandConstant('{app}\LivingCurse'));
      if not FileExists(BackupDinput) then
      begin
        CopyFile(TargetDinput, BackupDinput, False);
        Log(ExpandConstant('{cm:BackupMsg}'));
      end;
    end;
  end
  else if CurStep = ssPostInstall then
  begin
    IniPath := ExpandConstant('{app}\LivingCurse\config\living_curse.ini');
    ForceDirectories(ExtractFileDir(IniPath));
    IniContent :=
      '[General]' + #13#10 +
      'language = en' + #13#10 +
      'preset = Nightmare' + #13#10 +
      'enable_test_ipc = false' + #13#10 + #13#10 +
      '[Modules]' + #13#10 +
      'adaptive_ai_level_a = true' + #13#10 +
      'adaptive_ai_level_b_lua = false' + #13#10 +
      'nemesis_system = true' + #13#10 +
      'ai_director = true' + #13#10 +
      'eclipse_events = true' + #13#10 +
      'blood_bond = true' + #13#10 +
      'anti_cheese = true' + #13#10 +
      'affixes = true' + #13#10 +
      'gear_rework = true' + #13#10 +
      'stat_scaling_overhaul = true' + #13#10 +
      'enemy_scaling = true' + #13#10 +
      'audio_cues = true' + #13#10 +
      'boss_adaptation_banner = true' + #13#10 + #13#10 +
      '[Tuning]' + #13#10 +
      'adaptation_speed = 1.50' + #13#10 +
      'decay_rate = 0.60' + #13#10 +
      'max_elem_resist_cap = 0.50' + #13#10 +
      'max_phys_resist_cap = 0.30' + #13#10 +
      'heat_gain_rate = 1.40' + #13#10 +
      'audio_volume = 0.60' + #13#10 +
      'relax_runpast_after_boss_attempt = false' + #13#10;
    SaveStringToFile(IniPath, IniContent, False);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  TargetDinput, BackupDinput, ModDir: string;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    TargetDinput := ExpandConstant('{app}\dinput8.dll');
    BackupDinput := ExpandConstant('{app}\LivingCurse\dinput8.dll.orig_backup');
    ModDir := ExpandConstant('{app}\LivingCurse');

    if FileExists(BackupDinput) then
    begin
      if CopyFile(BackupDinput, TargetDinput, False) then
        DeleteFile(BackupDinput);
    end;

    RemoveDir(ModDir);
  end;
end;
