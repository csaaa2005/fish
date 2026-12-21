unit FishVideo;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes;

{ 用 FishVideo.py（Python + OpenCV）把视频转成 240×240 JPEG 帧 }
function VideoExtract(const Src, OutDir: string; Fps, Quality, MaxSec: Integer;
  out Frames: Integer; out ActualFps: Double): Boolean;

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
  cand: array[0..3] of string;
  i: Integer;
begin
  Result := '';
  cand[0] := GetEnvironmentVariable('LOCALAPPDATA') + '\Programs\Python\Python37\python.exe';
  cand[1] := 'C:\Python37\python.exe';
  cand[2] := 'C:\Python39\python.exe';
  cand[3] := 'C:\Python311\python.exe';
  for i := 0 to 3 do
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
  bat, logFile, cmd: string;
  sl: TStringList;
  si: TStartupInfo;
  pi: TProcessInformation;
begin
  Result := False;
  Log := '';
  logFile := IncludeTrailingPathDelimiter(GetEnvironmentVariable('TEMP')) + 'fishvideo_out.txt';
  bat := IncludeTrailingPathDelimiter(GetEnvironmentVariable('TEMP')) + 'fishvideo_run.bat';
  if FileExists(logFile) then
    DeleteFile(logFile);
  sl := TStringList.Create;
  try
    sl.Add('@echo off');
    sl.Add(Args + ' > "' + logFile + '" 2>&1');
    sl.SaveToFile(bat);
  finally
    sl.Free;
  end;
  FillChar(si, SizeOf(si), 0);
  si.cb := SizeOf(si);
  FillChar(pi, SizeOf(pi), 0);
  cmd := 'cmd.exe /c "' + bat + '"';
  if not CreateProcess(nil, PChar(cmd), nil, nil, False, CREATE_NO_WINDOW, nil, nil, si, pi) then
    Exit;
  WaitForSingleObject(pi.hProcess, 180000);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  Result := True;
  if FileExists(logFile) then
  begin
    sl := TStringList.Create;
    try
      sl.LoadFromFile(logFile);
      Log := sl.Text;
    finally
      sl.Free;
    end;
  end;
  GLog := Log;
end;

function VideoExtract(const Src, OutDir: string; Fps, Quality, MaxSec: Integer;
  out Frames: Integer; out ActualFps: Double): Boolean;
var
  py, script, args, log, sf: string;
begin
  Frames := 0;
  ActualFps := Fps;
  py := FindPython;
  script := ExtractFilePath(ParamStr(0)) + 'FishVideo.py';
  if not FileExists(script) then
    script := ExtractFilePath(ParamStr(0)) + 'delphi\FishVideo.py';
  args := '"' + py + '" "' + script + '" extract "' + Src + '" "' + OutDir + '" ' +
    IntToStr(Fps) + ' ' + IntToStr(Quality) + ' ' + IntToStr(MaxSec);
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
