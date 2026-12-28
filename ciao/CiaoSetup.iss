; Ciao installer, GPL-3.0-or-later. Build using Inno Setup 6.
#ifndef StageDir
  #define StageDir ".\stage"
#endif
#ifndef OutputPath
  #define OutputPath ".\dist"
#endif
[Setup]
AppId={{EFAEF8F5-831E-4A58-AB9D-4A72D6FA963B}
AppName=Ciao
AppVersion=1.5.1
AppVerName=Ciao 1.5.1
AppPublisher=Tiwa
AppPublisherURL=https://github.com/overlytiwa/Ciao
AppSupportURL=https://github.com/overlytiwa/Ciao/issues
DefaultDirName={autopf}\Ciao
DefaultGroupName=Ciao
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.22000
OutputDir={#OutputPath}
OutputBaseFilename=CiaoSetup
SetupIconFile={#StageDir}\Ciao.ico
UninstallDisplayIcon={app}\Ciao.exe
LicenseFile={#StageDir}\LICENSES.txt
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
SetupLogging=yes
#ifdef CiaoSignEnabled
SignTool=CiaoSign
SignedUninstaller=yes
#endif

[Files]
Source: "{#StageDir}\Ciao.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\direct_connection.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\direct_connection.cs"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\wifi_qr_code.cs"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\now_playing.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\now_playing.cs"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\CiaoNowPlaying.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\Ciao.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\LICENSES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\README.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\GUIDE.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\WIFI-CONTROL.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\HDR-TEST.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\VERIFICATION.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\PHONE-FRAMES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\THIRD-PARTY-NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#StageDir}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StageDir}\Ciao-source.zip"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Ciao"; Filename: "{app}\Ciao.exe"; AppUserModelID: "Tiwa.Ciao.NowPlaying"
Name: "{group}\Ciao licences"; Filename: "{app}\LICENSES.txt"
Name: "{group}\Ciao guide"; Filename: "{app}\GUIDE.txt"
Name: "{group}\Wi-Fi control guide"; Filename: "{app}\WIFI-CONTROL.txt"
Name: "{group}\HDR and SDR test"; Filename: "{app}\HDR-TEST.txt"
Name: "{group}\Uninstall Ciao"; Filename: "{uninstallexe}"

[Run]
; Run in the original signed-in user's context, even when setup was elevated.
Filename: "{app}\Ciao.exe"; Parameters: "--enable-startup"; Flags: runasoriginaluser runhidden waituntilterminated
Filename: "{app}\Ciao.exe"; Description: "Start Ciao"; Flags: runasoriginaluser nowait

[UninstallRun]
Filename: "{app}\Ciao.exe"; Parameters: "--quit"; Flags: runhidden waituntilterminated; RunOnceId: "StopCiao"

[Code]
const FirewallName = 'Ciao AirPlay (Private)';

function FirewallCommand(Arguments: String): Boolean;
var Code: Integer;
begin
  Result := Exec(ExpandConstant('{sys}\netsh.exe'), Arguments, '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
end;

procedure RemoveFirewall;
begin
  FirewallCommand('advfirewall firewall delete rule name="' + FirewallName + '" program="' + ExpandConstant('{app}\Ciao.exe') + '"');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var Code: Integer;
begin
  Result := '';
  if FileExists(ExpandConstant('{app}\Ciao.exe')) then
    if not Exec(ExpandConstant('{app}\Ciao.exe'), '--quit', '', SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      Result := 'Ciao is still running. Quit Ciao from its tray menu, then retry.';
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    RemoveFirewall;
    if not FirewallCommand('advfirewall firewall add rule name="' + FirewallName + '" dir=in action=allow program="' + ExpandConstant('{app}\Ciao.exe') + '" enable=yes profile=private remoteip=localsubnet edge=no') then
      RaiseException('Windows could not create Ciao''s private-network firewall rule. Setup cannot finish.');
  end;
end;

procedure RemoveStartup;
var Profiles: TArrayOfString; I: Integer; Key, Command, AppCommand: String;
begin
  AppCommand := '"' + ExpandConstant('{app}\Ciao.exe') + '"';
  // Remove only entries which point at this installation, across loaded users.
  if RegGetSubkeyNames(HKEY_USERS, '', Profiles) then
    for I := 0 to GetArrayLength(Profiles) - 1 do begin
      Key := Profiles[I] + '\Software\Microsoft\Windows\CurrentVersion\Run';
      if RegQueryStringValue(HKEY_USERS, Key, 'Ciao', Command) then
        if CompareText(Command, AppCommand) = 0 then RegDeleteValue(HKEY_USERS, Key, 'Ciao');
    end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then begin
    RemoveStartup;
    RemoveFirewall;
  end;
end;
