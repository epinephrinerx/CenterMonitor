#ifndef AppVersion
#define AppVersion "0.1.0"
#endif
[Setup]
AppId={{9A11A44C-6E6E-47D6-BA40-004C3A7E0040}
AppName=CenterMonitor Bridge
AppVersion={#AppVersion}
DefaultDirName={autopf}\CenterMonitor
DefaultGroupName=CenterMonitor
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=yes
AppMutex=CenterMonitorBridgeMutex
OutputDir=Output
OutputBaseFilename=CenterMonitor-Setup-{#AppVersion}
Uninstallable=yes

[Tasks]
Name: "autostart"; Description: "Start with Windows"
Name: "flash"; Description: "Flash firmware to the board now"; Flags: unchecked

[Files]
Source: "..\dist\CenterMonitorBridge\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "vendor\com0com-extracted\*"; DestDir: "{tmp}\com0com"; Flags: deleteafterinstall recursesubdirs createallsubdirs

[Icons]
Name: "{group}\CenterMonitor Bridge"; Filename: "{app}\CenterMonitorBridge.exe"
Name: "{group}\Uninstall"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\CenterMonitorBridge.exe"; Parameters: "--set-autostart on"; Flags: runasoriginaluser waituntilterminated; Tasks: autostart
Filename: "{app}\CenterMonitorBridge.exe"; Parameters: "--set-autostart off"; Flags: runasoriginaluser waituntilterminated; Tasks: not autostart
Filename: "{app}\CenterMonitorBridge.exe"; Description: "Open CenterMonitor Bridge"; Flags: runasoriginaluser nowait postinstall skipifsilent

[UninstallDelete]
Type: files; Name: "{app}\com0com_pairs.txt"
Type: files; Name: "{app}\com0com_path.txt"
Type: files; Name: "{app}\com0com_installed_by_us.txt"
Type: filesandordirs; Name: "{commonappdata}\CenterMonitor"

[Code]
type
  TPortPair = record
    Index: Integer;
    A: String;
    B: String;
  end;
  TPortPairs = array of TPortPair;
var
  BoardPage: TWizardPage;
  BoardBox: TNewComboBox;
  SetupcPath, SysHost, SysBridge, AiHost, AiBridge: String;
  DriverFailed: Boolean;
  InstalledDriver: Boolean;
  CommandNumber: Integer;
  Pairs: TPortPairs;

function SetEnvironmentVariable(Name, Value: String): Integer;
  external 'SetEnvironmentVariableW@kernel32.dll stdcall';

function Quote(Value: String): String;
begin
  Result := '"' + Value + '"';
end;

function ValidPort(Value: String): Boolean;
var I: Integer;
begin
  Value := Uppercase(Trim(Value));
  Result := False;
  if (Length(Value) < 4) or (Copy(Value, 1, 3) <> 'COM') then exit;
  for I := 4 to Length(Value) do
    if (Value[I] < '0') or (Value[I] > '9') then exit;
  Result := StrToIntDef(Copy(Value, 4, MaxInt), 0) > 0;
end;

function BoardPort: String;
begin
  Result := Uppercase(Trim(BoardBox.Text));
end;

function EffectiveBoardPort: String;
begin
  Result := BoardPort;
  if Result = '' then Result := 'COM5';
end;

function StopBridge: Boolean;
var Code: Integer;
begin
  Result := False;
  if CheckForMutexes('CenterMonitorFlashMutex') then exit;
  Result := True;
  if not CheckForMutexes('CenterMonitorBridgeMutex') then exit;
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM CenterMonitorBridge.exe /F',
    '', SW_HIDE, ewWaitUntilTerminated, Code);
  Result := not CheckForMutexes('CenterMonitorBridgeMutex');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not StopBridge then
    Result := 'CenterMonitor is busy or firmware flashing is in progress. Wait for flashing to finish and close the bridge before retrying.';
end;

procedure InitializeWizard;
var
  Names: TArrayOfString;
  I: Integer;
  Port: String;
  Warning: TNewStaticText;
begin
  SysHost := 'COM20'; SysBridge := 'COM21';
  AiHost := 'COM22'; AiBridge := 'COM23';
  BoardPage := CreateCustomPage(wpSelectTasks, 'Board serial port',
    'Select the USB board port or type its COM name.');
  Warning := TNewStaticText.Create(BoardPage);
  Warning.Parent := BoardPage.Surface;
  Warning.Caption := 'Close SystemMonitor/AIMonitor serial apps using the board port before flashing.';
  Warning.WordWrap := True;
  Warning.SetBounds(0, 0, BoardPage.SurfaceWidth, ScaleY(45));
  BoardBox := TNewComboBox.Create(BoardPage);
  BoardBox.Parent := BoardPage.Surface;
  BoardBox.Style := csDropDown;
  BoardBox.SetBounds(0, ScaleY(55), BoardPage.SurfaceWidth, ScaleY(24));
  if RegGetValueNames(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if Pos('COM0COM', Uppercase(Names[I])) = 0 then
        if RegQueryStringValue(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names[I], Port) then
          if ValidPort(Port) and (BoardBox.Items.IndexOf(Uppercase(Port)) < 0) then
            BoardBox.Items.Add(Uppercase(Port));
  if BoardBox.Items.Count > 0 then BoardBox.ItemIndex := 0
  else BoardBox.Text := 'COM5';
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = BoardPage.ID then
    if (WizardIsTaskSelected('flash') and (BoardPort = '')) or
       ((BoardPort <> '') and not ValidPort(BoardPort)) then
    begin
      MsgBox('Enter a board COM port such as COM5 before continuing.', mbError, MB_OK);
      Result := False;
    end;
end;

function SetupCommand(Parameters: String; var Output: String): Boolean;
var
  Code: Integer;
  OutputPath, Command: String;
  Raw: AnsiString;
begin
  Result := False;
  Output := '';
  if not FileExists(SetupcPath) then exit;
  CommandNumber := CommandNumber + 1;
  OutputPath := ExpandConstant('{tmp}\centermonitor-setupc-') + IntToStr(CommandNumber) + '.txt';
  Command := '/D /S /C "' + Quote(SetupcPath) + ' --silent ' + Parameters +
    ' > ' + Quote(OutputPath) + ' 2>&1"';
  if Exec(ExpandConstant('{cmd}'), Command, ExtractFileDir(SetupcPath), SW_HIDE, ewWaitUntilTerminated, Code) then
    Result := Code = 0;
  if LoadStringFromFile(OutputPath, Raw) then Output := String(Raw);
  DeleteFile(OutputPath);
  Log('setupc ' + Parameters + ': ' + Output);
end;

function PairSlot(Index: Integer): Integer;
var I: Integer;
begin
  for I := 0 to GetArrayLength(Pairs) - 1 do
    if Pairs[I].Index = Index then begin Result := I; exit; end;
  Result := GetArrayLength(Pairs);
  SetArrayLength(Pairs, Result + 1);
  Pairs[Result].Index := Index;
end;

function ReadPairs: Boolean;
var
  Output, Line, DeviceName, Port: String;
  Lines: TStringList;
  I, J, K, Slot, Index: Integer;
begin
  SetArrayLength(Pairs, 0);
  Result := SetupCommand('list', Output);
  if not Result then exit;
  Lines := TStringList.Create;
  try
    Lines.Text := Output;
    for I := 0 to Lines.Count - 1 do
    begin
      Line := Uppercase(Trim(Lines[I]));
      if (Copy(Line, 1, 4) = 'CNCA') or (Copy(Line, 1, 4) = 'CNCB') then
      begin
        J := 5;
        while J <= Length(Line) do
        begin
          if (Line[J] < '0') or (Line[J] > '9') then break;
          J := J + 1;
        end;
        DeviceName := Copy(Line, 1, J - 1);
        Index := StrToIntDef(Copy(DeviceName, 5, MaxInt), -1);
        K := Pos('PORTNAME=', Line);
        if (Index < 0) or (K = 0) then
        begin
          Result := False;
          exit;
        end;
        if (Index >= 0) and (K > 0) then
        begin
          Port := Copy(Line, K + 9, MaxInt);
          J := 1;
          while J <= Length(Port) do
          begin
            if (Port[J] = ',') or (Port[J] = ' ') or (Port[J] = #9) then break;
            J := J + 1;
          end;
          Port := Copy(Port, 1, J - 1);
          Slot := PairSlot(Index);
          if Copy(DeviceName, 1, 4) = 'CNCA' then Pairs[Slot].A := Port
          else Pairs[Slot].B := Port;
        end;
      end;
    end;
  finally
    Lines.Free;
  end;
end;

function FindPair(A, B: String): Integer;
var I: Integer;
begin
  Result := -1;
  for I := 0 to GetArrayLength(Pairs) - 1 do
    if ((Pairs[I].A = A) and (Pairs[I].B = B)) or
       ((Pairs[I].A = B) and (Pairs[I].B = A)) then
    begin Result := I; exit; end;
end;

function PairStillMatches(Index: Integer; A, B: String): Boolean;
var I: Integer;
begin
  I := FindPair(A, B);
  Result := False;
  if I >= 0 then Result := Pairs[I].Index = Index;
end;

procedure CollectUsedPorts(Used: TStringList);
var
  Names: TArrayOfString;
  I: Integer;
  Port: String;
begin
  for I := 0 to GetArrayLength(Pairs) - 1 do
  begin Used.Add(Pairs[I].A); Used.Add(Pairs[I].B); end;
  if RegGetValueNames(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if RegQueryStringValue(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names[I], Port) then
        Used.Add(Uppercase(Port));
  Used.Add(BoardPort);
end;

function EnsurePair(StartNumber: Integer; var HostPort, BridgePort: String): Boolean;
var
  Used: TStringList;
  N, Slot: Integer;
  Output, A, B: String;
begin
  Result := False;
  if not ReadPairs then exit;
  Used := TStringList.Create;
  try
    CollectUsedPorts(Used);
    N := StartNumber;
    while N < 4095 do
    begin
      A := 'COM' + IntToStr(N); B := 'COM' + IntToStr(N + 1);
      Slot := FindPair(A, B);
      { The second search must not reuse the first search's shifted pair. }
      if (StartNumber = 22) and ((A = SysHost) or (B = SysBridge)) then Slot := -1;
      if Slot >= 0 then
      begin HostPort := A; BridgePort := B; Result := True; exit; end;
      if (Used.IndexOf(A) < 0) and (Used.IndexOf(B) < 0) then
      begin
        if not SetupCommand('install PortName=' + A + ' PortName=' + B, Output) then exit;
        if not ReadPairs then exit;
        Slot := FindPair(A, B);
        if Slot < 0 then exit;
        { Preserve earlier ownership records on upgrades; append each created pair immediately. }
        if not SaveStringToFile(ExpandConstant('{app}\com0com_pairs.txt'),
          IntToStr(Pairs[Slot].Index) + ' ' + A + ' ' + B + #13#10, True) then
          RaiseException('Cannot record created com0com pair.');
        HostPort := A; BridgePort := B; Result := True; exit;
      end;
      { Each collision search independently starts at COM24/25, then COM26/27, etc. }
      if N < 24 then N := 24 else N := N + 2;
    end;
  finally
    Used.Free;
  end;
end;

function IconExecutable(Value: String): String;
var Delimiter: Integer;
begin
  Value := Trim(Value);
  if Copy(Value, 1, 1) = '"' then
  begin
    Value := Copy(Value, 2, MaxInt);
    Delimiter := Pos('"', Value);
  end
  else Delimiter := Pos(',', Value);
  if Delimiter > 0 then Value := Copy(Value, 1, Delimiter - 1);
  Result := Trim(Value);
end;

function RegisteredSetupc(RootKey: Integer): String;
var
  Names: TArrayOfString;
  I: Integer;
  Key, DisplayName, Location, Icon, Candidate: String;
begin
  Result := '';
  if not RegGetSubkeyNames(RootKey, 'Software\Microsoft\Windows\CurrentVersion\Uninstall', Names) then exit;
  for I := 0 to GetArrayLength(Names) - 1 do
  begin
    Key := 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + Names[I];
    DisplayName := '';
    RegQueryStringValue(RootKey, Key, 'DisplayName', DisplayName);
    if (Pos('COM0COM', Uppercase(Names[I])) > 0) or
       (Pos('COM0COM', Uppercase(DisplayName)) > 0) then
    begin
      if RegQueryStringValue(RootKey, Key, 'InstallLocation', Location) then
      begin
        Candidate := AddBackslash(Location) + 'setupc.exe';
        if FileExists(Candidate) then begin Result := Candidate; exit; end;
      end;
      if RegQueryStringValue(RootKey, Key, 'DisplayIcon', Icon) then
      begin
        Candidate := AddBackslash(ExtractFileDir(IconExecutable(Icon))) + 'setupc.exe';
        if FileExists(Candidate) then begin Result := Candidate; exit; end;
      end;
    end;
  end;
end;

function LocateSetupc: String;
begin
  Result := RegisteredSetupc(HKLM64);
  if Result <> '' then exit;
  Result := RegisteredSetupc(HKLM32);
  if Result <> '' then exit;
  Result := RegisteredSetupc(HKCU);
  if Result <> '' then exit;
  Result := ExpandConstant('{autopf}\com0com\setupc.exe');
  if FileExists(Result) then exit;
  Result := ExpandConstant('{pf32}\com0com\setupc.exe');
  if FileExists(Result) then exit;
  Result := '';
end;

procedure RecordDriver;
var Owned: String;
begin
  if InstalledDriver then Owned := '1' else Owned := '0';
  if not SaveStringToFile(ExpandConstant('{app}\com0com_path.txt'), SetupcPath, False) then
    RaiseException('Cannot record com0com setupc path.');
  if not SaveStringToFile(ExpandConstant('{app}\com0com_installed_by_us.txt'), Owned, False) then
    RaiseException('Cannot record com0com installation ownership.');
end;

function InstallDriver: Boolean;
var
  Code: Integer;
  Owned: AnsiString;
begin
  Result := False;
  { Ownership survives upgrades, but a pre-existing third-party driver is not ours. }
  InstalledDriver := False;
  if LoadStringFromFile(ExpandConstant('{app}\com0com_installed_by_us.txt'), Owned) then
    InstalledDriver := Trim(String(Owned)) = '1';
  SetupcPath := LocateSetupc;
  if SetupcPath <> '' then
  begin
    RecordDriver;
    Result := True;
    exit;
  end;
  { Documented NSIS environment switches prevent default pairs and shortcuts. }
  SetEnvironmentVariable('CNC_INSTALL_START_MENU_SHORTCUTS', 'NO');
  SetEnvironmentVariable('CNC_INSTALL_CNCA0_CNCB0_PORTS', 'NO');
  SetEnvironmentVariable('CNC_INSTALL_COMX_COMX_PORTS', 'NO');
  if not Exec(ExpandConstant('{tmp}\com0com\Setup_com0com_v3.0.0.0_W7_x64_signed.exe'),
      '/S /D=' + ExpandConstant('{autopf}\com0com'),
      '', SW_HIDE, ewWaitUntilTerminated, Code) then exit;
  if (Code <> 0) and (Code <> 3010) then exit;
  SetupcPath := LocateSetupc;
  if SetupcPath = '' then exit;
  InstalledDriver := True;
  RecordDriver;
  Result := True;
end;

procedure WriteDefaults;
var Auto, Board, Json: String;
begin
  if WizardIsTaskSelected('autostart') then Auto := 'true' else Auto := 'false';
  Board := EffectiveBoardPort;
  Json := '{"board":"' + Board + '","sys":"' + SysBridge + '","ai":"' + AiBridge +
    '","autostart":' + Auto + '}' + #13#10;
  if not ForceDirectories(ExpandConstant('{commonappdata}\CenterMonitor')) then
    RaiseException('Cannot create CenterMonitor defaults directory.');
  if not SaveStringToFile(ExpandConstant('{commonappdata}\CenterMonitor\defaults.json'), Json, False) then
    RaiseException('Cannot write CenterMonitor defaults.');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
  FlashOK: Boolean;
begin
  { Files, including the NSIS installers, exist at ssPostInstall. }
  if CurStep <> ssPostInstall then exit;
  DriverFailed := not InstallDriver;
  if not DriverFailed then
  begin
    if not EnsurePair(20, SysHost, SysBridge) then DriverFailed := True;
    if not EnsurePair(22, AiHost, AiBridge) then DriverFailed := True;
  end;
  if DriverFailed then
    MsgBox('com0com installation or port creation failed (possibly HVCI/Secure Boot). ' +
      'Install/configure com0com manually. The bridge will still be installed.', mbError, MB_OK);
  WriteDefaults;
  if WizardIsTaskSelected('flash') then
  begin
    FlashOK := Exec(ExpandConstant('{app}\CenterMonitorBridge.exe'),
      '--flash --port ' + BoardPort, '', SW_SHOW, ewWaitUntilTerminated, Code);
    if not FlashOK or (Code <> 0) then
      MsgBox('Firmware flash failed. Try again from the bridge tray menu. Installation will continue.',
        mbError, MB_OK);
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  Detail: String;
  RunBottom, RequiredBottom, ExtraHeight: Integer;
begin
  if CurPageID <> wpFinished then exit;
  Detail := 'Set SystemMonitor to ' + SysHost + ' and AIMonitor to ' + AiHost +
    '. Bridge endpoints: ' + SysBridge + ' / ' + AiBridge + '. Board: ' + EffectiveBoardPort + '.';
  if DriverFailed then Detail := Detail + #13#10 +
    'com0com is not ready. Install/configure com0com manually before starting the bridge.';
  WizardForm.FinishedLabel.Caption := WizardForm.FinishedLabel.Caption + #13#10#13#10 + Detail;
  RunBottom := WizardForm.RunList.Top + WizardForm.RunList.Height;
  WizardForm.FinishedLabel.AutoSize := False;
  WizardForm.FinishedLabel.WordWrap := True;
  WizardForm.FinishedLabel.AdjustHeight;
  WizardForm.RunList.Top := WizardForm.FinishedLabel.Top + WizardForm.FinishedLabel.Height + ScaleY(12);
  RequiredBottom := WizardForm.RunList.Top + ScaleY(50);
  if RequiredBottom > RunBottom then
  begin
    ExtraHeight := RequiredBottom - RunBottom;
    WizardForm.ClientHeight := WizardForm.ClientHeight + ExtraHeight;
    RunBottom := RequiredBottom;
  end;
  WizardForm.RunList.Height := RunBottom - WizardForm.RunList.Top;
end;

function ParseOwnedPair(Line: String; var Index: Integer; var A, B: String): Boolean;
var Space: Integer;
begin
  Result := False;
  Line := Trim(Line); Space := Pos(' ', Line);
  if Space = 0 then exit;
  Index := StrToIntDef(Copy(Line, 1, Space - 1), -1);
  Line := Trim(Copy(Line, Space + 1, MaxInt)); Space := Pos(' ', Line);
  if Space = 0 then exit;
  A := Uppercase(Copy(Line, 1, Space - 1));
  B := Uppercase(Trim(Copy(Line, Space + 1, MaxInt)));
  Result := (Index >= 0) and ValidPort(A) and ValidPort(B);
end;

procedure RemoveAutostart;
var
  Sids: TArrayOfString;
  I: Integer;
  RunKey: String;
begin
  RunKey := 'Software\Microsoft\Windows\CurrentVersion\Run';
  RegDeleteValue(HKCU, RunKey, 'CenterMonitorBridge');
  if RegGetSubkeyNames(HKU, '', Sids) then
    for I := 0 to GetArrayLength(Sids) - 1 do
      if Copy(Sids[I], 1, 4) = 'S-1-' then
        RegDeleteValue(HKU, Sids[I] + '\' + RunKey, 'CenterMonitorBridge');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Lines: TArrayOfString;
  Stored: AnsiString;
  I, Index: Integer;
  A, B, Output: String;
  Code: Integer;
  DriverUninstaller, DriverDirectory: String;
begin
  if CurUninstallStep <> usUninstall then exit;
  if not StopBridge then
    RaiseException('Firmware flashing is in progress or the bridge is busy. Close it after flashing finishes, then retry uninstall.');
  RemoveAutostart;
  if LoadStringFromFile(ExpandConstant('{app}\com0com_path.txt'), Stored) then
    SetupcPath := Trim(String(Stored));
  if FileExists(SetupcPath) and
     LoadStringsFromFile(ExpandConstant('{app}\com0com_pairs.txt'), Lines) then
    for I := 0 to GetArrayLength(Lines) - 1 do
      if ParseOwnedPair(Lines[I], Index, A, B) then
        if ReadPairs then
          if PairStillMatches(Index, A, B) then
            if not SetupCommand('remove ' + IntToStr(Index), Output) then
              Log('Could not remove recorded com0com pair ' + IntToStr(Index));
  InstalledDriver := False;
  if LoadStringFromFile(ExpandConstant('{app}\com0com_installed_by_us.txt'), Stored) then
    InstalledDriver := Trim(String(Stored)) = '1';
  { A failed list is not evidence of an empty installation. }
  if InstalledDriver and FileExists(SetupcPath) then
    if ReadPairs then
      if GetArrayLength(Pairs) = 0 then
      begin
        DriverDirectory := ExtractFileDir(SetupcPath);
        DriverUninstaller := AddBackslash(DriverDirectory) + 'uninstall.exe';
        if FileExists(DriverUninstaller) then
        begin
          if not Exec(DriverUninstaller, '/S _?=' + DriverDirectory,
              DriverDirectory, SW_HIDE, ewWaitUntilTerminated, Code) then
            Log('Could not start the owned com0com uninstaller.')
          else if Code <> 0 then
            Log('Owned com0com uninstaller failed: ' + IntToStr(Code));
        end;
      end;
end;
