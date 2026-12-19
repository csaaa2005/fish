program FishPCUpdater;

{$APPTYPE CONSOLE}

uses
  System.SysUtils, System.Classes, Winapi.Windows, Winapi.ShellAPI;

{ 把 SrcDir 下所有文件复制到 DstDir（覆盖） }
procedure CopyTree(const SrcDir, DstDir: string);
var
  rec: TSearchRec;
  p, d, name: string;
begin
  p := IncludeTrailingPathDelimiter(SrcDir);
  d := IncludeTrailingPathDelimiter(DstDir);
  if System.SysUtils.FindFirst(p + '*.*', faAnyFile, rec) = 0 then
  begin
    repeat
      if (rec.Name <> '.') and (rec.Name <> '..') then
      begin
        name := rec.Name;
        if (rec.Attr and faDirectory) <> 0 then
        begin
          ForceDirectories(d + name);
          CopyTree(p + name, d + name);
        end
        else
          CopyFile(PChar(p + name), PChar(d + name), False);
      end;
    until System.SysUtils.FindNext(rec) <> 0;
    System.SysUtils.FindClose(rec);
  end;
end;

var
  SrcDir, DstDir: string;
  ParentPid: Cardinal;
  h: THandle;
begin
  { 用法: FishPCUpdater.exe <临时目录> <程序目录> <父进程PID> }
  if ParamCount < 3 then
    Halt(1);
  SrcDir := IncludeTrailingPathDelimiter(ParamStr(1));
  DstDir := IncludeTrailingPathDelimiter(ParamStr(2));
  ParentPid := StrToIntDef(ParamStr(3), 0);

  { 等主程序退出（最多 15 秒） }
  if ParentPid <> 0 then
  begin
    h := OpenProcess(SYNCHRONIZE, False, ParentPid);
    if h <> 0 then
    begin
      WaitForSingleObject(h, 15000);
      CloseHandle(h);
    end;
  end;
  Sleep(500);

  CopyTree(SrcDir, DstDir);

  ShellExecute(0, 'open', PChar(DstDir + 'FishPC.exe'), nil, nil, SW_SHOWNORMAL);
  Sleep(300);
end.
