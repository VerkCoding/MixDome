; SPDX-License-Identifier: AGPL-3.0-only
; Copyright (C) 2026 VerkCoding
;
; MixDome's installer, for Inno Setup 7. The VST3 bundle goes into the folder every
; host scans, C:\Program Files\Common Files\VST3; the user guide (README.md, and README.vi.md in Vietnamese,
; with its pictures in docs\images), the licence and the notices go into Program Files\MixDome with the
; uninstaller. tools/package.py builds it and passes:
;
;   /DMixDomeVersion=0.0.3  /DBundle=<the built MixDome.vst3>  /DRepo=<this repository>  /O<out>
;
; Administrator rights by default. /CURRENTUSER on Setup's command line installs for the current
; user alone (the bundle into %LOCALAPPDATA%\Programs\Common\VST3): for the tests, which then
; need no consent prompt; the wizard does not offer it.

#ifndef MixDomeVersion
  #error MixDomeVersion is not defined (tools/package.py passes it)
#endif
#ifndef Bundle
  #error Bundle is not defined (tools/package.py passes it)
#endif
#ifndef Repo
  #error Repo is not defined (tools/package.py passes it)
#endif

[Setup]
; never changed: Windows knows the installed MixDome by it, and a later version installs over it
AppId={{A5A4F58D-C19F-4705-A311-3FB2848162F4}
AppName=MixDome
AppVersion={#MixDomeVersion}
AppVerName=MixDome {#MixDomeVersion} (beta)
AppPublisher=VerkCoding
AppPublisherURL=https://github.com/VerkCoding/MixDome
AppSupportURL=https://github.com/VerkCoding/MixDome/issues
AppCopyright=Copyright (C) 2026 VerkCoding
VersionInfoVersion={#MixDomeVersion}
VersionInfoDescription=MixDome {#MixDomeVersion} Setup
SetupArchitecture=x64
DefaultDirName={autopf}\MixDome
; the welcome page says where the plug-ins go and to close the DAW (Inno Setup 6 and later
; leave it out unless told)
DisableWelcomePage=no
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=commandline
; a host that has the plug-in loaded is never closed by Setup: it asks the user to close it
CloseApplications=no
RestartApplications=no
OutputBaseFilename=MixDome-{#MixDomeVersion}-setup
SetupIconFile={#Bundle}\PlugIn.ico
UninstallDisplayIcon={app}\MixDome.ico
UninstallDisplayName=MixDome {#MixDomeVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern

[Messages]
WelcomeLabel2=This will install [name/ver] on your computer: the VST3 plug-ins MixDome Node, MixDome FX Return, MixDome Bus First, MixDome Bus Last and MixDome Stage, into the folder every DAW scans for VST3 plug-ins.%n%nPlease close your DAW before you go on.
FinishedLabelNoIcons=Setup has finished installing [name] on your computer.%n%nOpen your DAW and let it find the plug-ins (REAPER: Preferences, Plug-ins, VST, Re-scan; Cubase and Studio Pro look when they start). They are listed under VerkCoding: MixDome Node goes last on each track, MixDome FX Return last on each effect return, a MixDome Bus First and a MixDome Bus Last at the start and the end of each bus with effects, and MixDome Stage last on the master, with a Bus First first on it if the master has effects. The user guide, README.md (in Vietnamese, README.vi.md), is in the MixDome folder under Program Files.

[Files]
Source: "{#Bundle}\*"; DestDir: "{autocf}\VST3\MixDome.vst3"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Repo}\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Repo}\README.vi.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Repo}\docs\images\*"; DestDir: "{app}\docs\images"; Flags: ignoreversion
Source: "{#Repo}\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#Repo}\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Bundle}\PlugIn.ico"; DestDir: "{app}"; DestName: "MixDome.ico"; Flags: ignoreversion

[Code]
const
  GENERIC_WRITE = $40000000;
  OPEN_EXISTING = 3;

function CreateFileW (lpFileName: String; dwDesiredAccess, dwShareMode: Cardinal; lpSecurityAttributes: NativeInt;
  dwCreationDisposition, dwFlagsAndAttributes: Cardinal; hTemplateFile: NativeInt): NativeInt;
  external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle (hObject: NativeInt): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';

// The plug-in's module, where this install puts it.
function ModulePath (): String;
begin
  Result := ExpandConstant ('{autocf}\VST3\MixDome.vst3\Contents\x86_64-win\MixDome.vst3');
end;

// True while a program has the module loaded: Windows then lets nobody open it for writing.
function ModuleInUse (): Boolean;
var
  H: NativeInt;
begin
  Result := False;
  if not FileExists (ModulePath ()) then
    exit;
  H := CreateFileW (ModulePath (), GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
  if H = -1 then
    Result := True
  else
    CloseHandle (H);
end;

const
  InUseText = 'MixDome is loaded by a program that is running (a DAW, or a plug-in scanner). Close it, then run this again.';

function PrepareToInstall (var NeedsRestart: Boolean): String;
begin
  Result := '';
  if ModuleInUse () then
    Result := InUseText;
end;

function InitializeUninstall (): Boolean;
begin
  Result := True;
  if ModuleInUse () then
  begin
    if not UninstallSilent () then
      MsgBox (InUseText, mbError, MB_OK);
    Result := False;
  end;
end;

// After the files are gone: the window's data (WebView2's, with the window's own settings) is
// the user's, so it goes only if they say so; a silent uninstall keeps it.
procedure CurUninstallStepChanged (CurUninstallStep: TUninstallStep);
var
  Data: String;
begin
  if CurUninstallStep <> usPostUninstall then
    exit;
  Data := ExpandConstant ('{localappdata}\MixDome');
  if UninstallSilent () or not DirExists (Data) then
    exit;
  if MsgBox ('Remove the Stage window''s data and settings too?' + #13#10 + Data, mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
    DelTree (Data, True, True, True);
end;
