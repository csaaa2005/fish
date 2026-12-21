unit FishVideo;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes;

{ 用 FishVideo.py（Python + OpenCV）把视频转成 240×240 JPEG 帧 }
function VideoExtract(const Src, OutDir: string; Fps, Quality, MaxSec: Integer;
  out Frames: Integer; out ActualFps: Double; const FitMode: string): Boolean;

{ 把帧目录打成 FVID 文件（头 + 索引 + JPEG 帧），并校验大小 }
function VideoPack(const InDir, OutFile: string; Fps: Integer;
  out Frames, Total: Integer): Boolean;

function FishVideoLog: string;

implementation

var
  GLog: string = '';

function FishVideoLog: string;
begin
  Result := GLog;
end;

function FindPython: string;
var
  cand: array[0..4] of string;
  i: Integer;
begin
  Result := '';
  { 优先用随包放在 FishPC.exe 旁边的 python\python.exe（发布包），再用本机安装的 }
  cand[0] := IncludeTrailingPathDelimiter(ExtractFilePath(ParamStr(0))) + 'python\python.exe';
  cand[1] := GetEnvironmentVariable('LOCALAPPDATA') + '\Programs\Python\Python37\python.exe';
  cand[2] := 'C:\Python37\python.exe';
  cand[3] := 'C:\Python39\python.exe';
  cand[4] := 'C:\Python311\python.exe';
  for i := 0 to 4 do
    if (cand[i] <> '') and FileExists(cand[i]) then
    begin
      Result := cand[i];
      Exit;
    end;
  if Result = '' then
    Result := 'python';
end;

function GetKeyVal(const Log, Key: string): string;
var
  lines: TStringList;
  i, p: Integer;
begin
  Result := '';
  lines := TStringList.Create;
  try
    lines.Text := Log;
    for i := 0 to lines.Count - 1 do
    begin
      p := Pos(Key + '=', lines[i]);
      if p > 0 then
      begin
        Result := Trim(Copy(lines[i], p + Length(Key) + 1, Length(lines[i])));
        Break;
      end;
    end;
  finally
    lines.Free;
  end;
end;

function RunScript(const Args: string; out Log: string): Boolean;
var
  logFile, errmsg: string;
  sl: TStringList;
  si: TStartupInfo;
  pi: TProcessInformation;
  sa: TSecurityAttributes;
  hLog, hNul: THandle;
  ok: Boolean;
begin
  Result := False;
  Log := '';
  logFile := IncludeTrailingPathDelimiter(GetEnvironmentVariable('TEMP')) + 'fishvideo_out_' +
    IntToStr(GetTickCount) + '.txt';
  FillChar(sa, SizeOf(sa), 0);
  sa.nLength := SizeOf(sa);
  sa.bInheritHandle := True;
  hLog := CreateFile(PChar(logFile), GENERIC_WRITE, FILE_SHARE_READ or FILE_SHARE_WRITE,
    @sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if hLog = INVALID_HANDLE_VALUE then
  begin
    { %TEMP% 写不了 → 退到 exe 所在目录 }
    logFile := ExtractFilePath(ParamStr(0)) + 'fishvideo_out_' + IntToStr(GetTickCount) + '.txt';
    hLog := CreateFile(PChar(logFile), GENERIC_WRITE, FILE_SHARE_READ or FILE_SHARE_WRITE,
      @sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  end;
  if hLog = INVALID_HANDLE_VALUE then
  begin
    GLog := 'cannot create log file: ' + IntToStr(GetLastError());
    Exit;
  end;
  hNul := CreateFile('NUL', GENERIC_READ, FILE_SHARE_READ or FILE_SHARE_WRITE,
    @sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  FillChar(si, SizeOf(si), 0);
  si.cb := SizeOf(si);
  si.dwFlags := STARTF_USESTDHANDLES or STARTF_USESHOWWINDOW;
  si.wShowWindow := SW_HIDE;
  si.hStdOutput := hLog;
  si.hStdError := hLog;
  si.hStdInput := hNul;
  FillChar(pi, SizeOf(pi), 0);
  { 直接 CreateProcess 运行 python —— 不写 .bat（%TEMP% 下建 bat 可能被拒绝访问） }
  ok := CreateProcess(nil, PChar(Args), nil, nil, True, CREATE_NO_WINDOW, nil, nil, si, pi);
  errmsg := '';
  if ok then
  begin
    WaitForSingleObject(pi.hProcess, 180000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    Result := True;
  end
  else
    errmsg := 'CreateProcess failed: ' + IntToStr(GetLastError());
  CloseHandle(hLog);
  if hNul <> INVALID_HANDLE_VALUE then
    CloseHandle(hNul);
  if FileExists(logFile) then
  begin
    sl := TStringList.Create;
    try
      sl.LoadFromFile(logFile);
      Log := sl.Text;
    finally
      sl.Free;
    end;
    DeleteFile(logFile);
  end;
  if Result then
    GLog := Log
  else
    GLog := errmsg;
end;

function VideoExtract(const Src, OutDir: string; Fps, Quality, MaxSec: Integer;
  out Frames: Integer; out ActualFps: Double; const FitMode: string): Boolean;
var
  py, script, args, log, sf: string;
begin
  Frames := 0;
  ActualFps := Fps;
  py := FindPython;
  script := ExtractFilePath(ParamStr(0)) + 'FishVideo.py';
  if not FileExists(script) then
    script := ExtractFilePath(ParamStr(0)) + 'delphi\FishVideo.py';
  if FitMode = '' then
    args := '"' + py + '" "' + script + '" extract "' + Src + '" "' + OutDir + '" ' +
      IntToStr(Fps) + ' ' + IntToStr(Quality) + ' ' + IntToStr(MaxSec)
  else
    args := '"' + py + '" "' + script + '" extract "' + Src + '" "' + OutDir + '" ' +
      IntToStr(Fps) + ' ' + IntToStr(Quality) + ' ' + IntToStr(MaxSec) + ' ' + FitMode;
  if not RunScript(args, log) then
    Exit(False);
  Result := GetKeyVal(log, 'ok') = '1';
  Frames := StrToIntDef(GetKeyVal(log, 'frames'), 0);
  sf := GetKeyVal(log, 'fps');
  sf := StringReplace(sf, '.', FormatSettings.DecimalSeparator, [rfReplaceAll]);
  ActualFps := StrToFloatDef(sf, Fps);
end;

function VideoPack(const InDir, OutFile: string; Fps: Integer;
  out Frames, Total: Integer): Boolean;
var
  py, script, args, log: string;
begin
  Frames := 0;
  Total := 0;
  py := FindPython;
  script := ExtractFilePath(ParamStr(0)) + 'FishVideo.py';
  if not FileExists(script) then
    script := ExtractFilePath(ParamStr(0)) + 'delphi\FishVideo.py';
  args := '"' + py + '" "' + script + '" pack "' + InDir + '" "' + OutFile + '" ' + IntToStr(Fps);
  if not RunScript(args, log) then
    Exit(False);
  Result := GetKeyVal(log, 'ok') = '1';
  Frames := StrToIntDef(GetKeyVal(log, 'frames'), 0);
  Total := StrToIntDef(GetKeyVal(log, 'total'), 0);
end;

end.
