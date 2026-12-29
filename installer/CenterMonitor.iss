#ifndef AppVersion
#define AppVersion "0.6.1"
#endif
[Setup]
AppId={{9A11A44C-6E6E-47D6-BA40-004C3A7E0040}
AppName=CenterMonitor Bridge
AppVersion={#AppVersion}
DefaultDirName={autopf}\CenterMonitor
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; StopBridge closes the Bridge itself; no AppMutex prompt (PHASE13 §4).
CloseApplications=no
OutputDir=Output
OutputBaseFilename=CenterMonitor-Setup-{#AppVersion}
Uninstallable=yes

[Tasks]
Name: "autostart"; Description: "Start with Windows"
Name: "flash"; Description: "Flash firmware to the board now"; Flags: unchecked

[Files]
Source: "..\dist\CenterMonitorBridge\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[InstallDelete]
; 0.3.0 and older put the shortcuts in a Start Menu folder.
Type: files; Name: "{autoprograms}\CenterMonitor\CenterMonitor Bridge.lnk"
Type: files; Name: "{autoprograms}\CenterMonitor\Uninstall.lnk"
Type: dirifempty; Name: "{autoprograms}\CenterMonitor"

[Icons]
Name: "{autoprograms}\CenterMonitor Bridge"; Filename: "{app}\CenterMonitorBridge.exe"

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
  SetupcPath, CleanupNote: String;
  CommandNumber: Integer;
  Pairs: TPortPairs;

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

function IsAutoSelection(Value: String): Boolean;
var S: String;
begin
  S := Uppercase(Trim(Value));
  Result := (S = '') or (S = 'AUTO') or (S = 'AUTO (DETECT)');
end;

function BoardPort: String;
begin
  if IsAutoSelection(BoardBox.Text) then Result := 'auto'
  else Result := Uppercase(Trim(BoardBox.Text));
end;

function EffectiveBoardPort: String;
begin
  Result := BoardPort;
end;

function GetTickCount: DWord;
external 'GetTickCount@kernel32.dll stdcall';

function BridgeProcessRunning: Boolean;
// Anything that goes wrong counts as "still running".
var
  Code: Integer;
  ListPath, Command: String;
  Raw: AnsiString;
begin
  Result := True;
  ListPath := ExpandConstant('{tmp}\cmtasks.txt');
  DeleteFile(ListPath);
  Command := '/D /S /C "' + Quote(ExpandConstant('{sys}\tasklist.exe')) +
    ' /FO CSV /NH /FI "IMAGENAME eq CenterMonitorBridge.exe" > ' + Quote(ListPath) + '"';
  if not Exec(ExpandConstant('{cmd}'), Command, '', SW_HIDE, ewWaitUntilTerminated, Code) then exit;
  if Code <> 0 then exit;
  if not LoadStringFromFile(ListPath, Raw) then exit;
  Result := Pos('CENTERMONITORBRIDGE.EXE', Uppercase(String(Raw))) > 0;
end;

function StopBridge: String;
// '' when the Bridge is gone, otherwise the message to show.
var
  Code: Integer;
  Start: DWord;
begin
  if CheckForMutexes('CenterMonitorFlashMutex') then
  begin
    Result := 'CenterMonitor is busy or firmware flashing is in progress. Wait for flashing to finish and close the bridge before retrying.';
    exit;
  end;
  // Always: a stuck Bridge may have released its mutex already. No /T.
  Exec(ExpandConstant('{sys}\taskkill.exe'), '/IM CenterMonitorBridge.exe /F',
    '', SW_HIDE, ewWaitUntilTerminated, Code);
  Start := GetTickCount;
  repeat
    if not CheckForMutexes('CenterMonitorBridgeMutex') then
      if not BridgeProcessRunning then
      begin
        Result := '';
        exit;
      end;
    Sleep(250);
  until GetTickCount - Start >= 10000;
  Result := 'CenterMonitor Bridge could not be closed. Close it in Task Manager, then retry.';
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := StopBridge;
end;

procedure InitializeWizard;
var
  Names: TArrayOfString;
  I: Integer;
  Port: String;
  Warning: TNewStaticText;
begin
  BoardPage := CreateCustomPage(wpSelectTasks, 'Board serial port',
    'Select Auto (detect), pick a USB board port, or type its COM name.');
  Warning := TNewStaticText.Create(BoardPage);
  Warning.Parent := BoardPage.Surface;
  Warning.Caption := 'Auto finds the CenterMonitor board by itself. Close SystemMonitor/AIMonitor serial apps using the board port before flashing.';
  Warning.WordWrap := True;
  Warning.SetBounds(0, 0, BoardPage.SurfaceWidth, ScaleY(45));
  BoardBox := TNewComboBox.Create(BoardPage);
  BoardBox.Parent := BoardPage.Surface;
  BoardBox.Style := csDropDown;
  BoardBox.SetBounds(0, ScaleY(55), BoardPage.SurfaceWidth, ScaleY(24));
  BoardBox.Items.Add('Auto (detect)');
  if RegGetValueNames(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names) then
    for I := 0 to GetArrayLength(Names) - 1 do
      if Pos('COM0COM', Uppercase(Names[I])) = 0 then
        if RegQueryStringValue(HKLM, 'HARDWARE\DEVICEMAP\SERIALCOMM', Names[I], Port) then
          if ValidPort(Port) and (BoardBox.Items.IndexOf(Uppercase(Port)) < 0) then
            BoardBox.Items.Add(Uppercase(Port));
  BoardBox.ItemIndex := 0;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = BoardPage.ID then
    if (not IsAutoSelection(BoardBox.Text)) and (not ValidPort(BoardBox.Text)) then
    begin
      MsgBox('Choose Auto (detect) or enter a board COM port such as COM5 before continuing.', mbError, MB_OK);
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

procedure WriteDefaults;
var Auto, Board, Json: String;
begin
  if WizardIsTaskSelected('autostart') then Auto := 'true' else Auto := 'false';
  Board := EffectiveBoardPort;
  Json := '{"board":"' + Board + '","host_mode":"tcp","sys_tcp_port":7781,"ai_tcp_port":7782' +
    ',"autostart":' + Auto + '}' + #13#10;
  if not ForceDirectories(ExpandConstant('{commonappdata}\CenterMonitor')) then
    RaiseException('Cannot create CenterMonitor defaults directory.');
  if not SaveStringToFile(ExpandConstant('{commonappdata}\CenterMonitor\defaults.json'), Json, False) then
    RaiseException('Cannot write CenterMonitor defaults.');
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

procedure CleanupCom0com;
// Best effort (PHASE5 section 11.1): never raises, never stops the install or uninstall.
var
  Lines: TArrayOfString;
  Stored: AnsiString;
  I, Index, Code: Integer;
  A, B, Output, Directory, Uninstaller, PairsFile, PathFile, OwnedFile: String;
  Owned, Removed: Boolean;
begin
  PairsFile := ExpandConstant('{app}\com0com_pairs.txt');
  PathFile := ExpandConstant('{app}\com0com_path.txt');
  OwnedFile := ExpandConstant('{app}\com0com_installed_by_us.txt');
  SetupcPath := '';
  try
    if LoadStringFromFile(PathFile, Stored) then SetupcPath := Trim(String(Stored));
    if LoadStringsFromFile(PairsFile, Lines) then
      for I := 0 to GetArrayLength(Lines) - 1 do
        if ParseOwnedPair(Lines[I], Index, A, B) then
        begin
          Removed := False;
          if FileExists(SetupcPath) then
            if ReadPairs then
            begin
              // A pair that no longer matches is already gone.
              Removed := not PairStillMatches(Index, A, B);
              if not Removed then Removed := SetupCommand('remove ' + IntToStr(Index), Output);
            end;
          if not Removed then
          begin
            Log('Could not remove recorded com0com pair ' + IntToStr(Index));
            CleanupNote := 'Could not remove an old com0com port pair; remove it in Device Manager if it shows an error.';
          end;
        end;
    Owned := False;
    if LoadStringFromFile(OwnedFile, Stored) then Owned := Trim(String(Stored)) = '1';
    if Owned then
    begin
      Directory := ExtractFileDir(SetupcPath);
      Uninstaller := AddBackslash(Directory) + 'uninstall.exe';
      if (SetupcPath = '') or not FileExists(Uninstaller) then
        CleanupNote := 'The old com0com driver was not found; remove com0com from Apps if it is still listed.'
      else if not Exec(Uninstaller, '/S _?=' + Directory, Directory, SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      begin
        Log('com0com uninstaller failed: ' + IntToStr(Code));
        CleanupNote := 'Removing the old com0com driver failed; remove com0com from Apps manually.';
      end;
    end;
  except
    Log('com0com cleanup error: ' + GetExceptionMessage);
    CleanupNote := 'Removing old com0com components failed; remove com0com from Apps manually.';
  end;
  DeleteFile(PairsFile);
  DeleteFile(PathFile);
  DeleteFile(OwnedFile);
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
  FlashOK: Boolean;
begin
  // Runs after files are copied; old com0com records still sit in the app folder on upgrades.
  if CurStep <> ssPostInstall then exit;
  CleanupCom0com;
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
  Detail, BoardDisplay: String;
  RunBottom, RequiredBottom, ExtraHeight: Integer;
begin
  if CurPageID <> wpFinished then exit;
  if EffectiveBoardPort = 'auto' then BoardDisplay := 'Auto' else BoardDisplay := EffectiveBoardPort;
  Detail := 'SystemMonitor -> TCP 127.0.0.1:7781' + #13#10 + 'AIMonitor -> TCP 127.0.0.1:7782' + #13#10 +
    'Board: ' + BoardDisplay + #13#10 +
    '(defaults - if you changed them in Settings, those are used)';
  if CleanupNote <> '' then Detail := Detail + #13#10#13#10 + CleanupNote;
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
var Problem: String;
begin
  if CurUninstallStep <> usUninstall then exit;
  Problem := StopBridge;
  if Problem <> '' then
    RaiseException(Problem);
  RemoveAutostart;
  CleanupCom0com;
end;
