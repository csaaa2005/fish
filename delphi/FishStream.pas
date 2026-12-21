unit FishStream;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, System.SyncObjs,
  System.Generics.Collections,
  FishSerial, FishWinUsb, FishCapture, FishLang, FishNet;

var
  { 当前截屏区域（屏幕坐标）：区域模式 240×240 / 屏幕模式整个显示器 }
  GCaptureRect: TRect;
  { <>0 时按该窗口的客户区截屏（窗口模式）；每帧重新计算，跟随窗口移动/缩放 }
  GCaptureHwnd: HWND = 0;
  { 是否保存过 240×240 的位置 }
  GHasCapturePos: Boolean = False;
  { 区域模式保存的左上角（注册表里存的是它） }
  GCaptureX: Integer = 0;
  GCaptureY: Integer = 0;

{ 取当前要截的屏幕矩形（窗口模式下按窗口客户区实时计算） }
function CurrentCaptureRect: TRect;

type
  TStreamThread = class(TThread)
  private
    FPort: string;
    FUseWinUsb: Boolean;
    FUseWifi: Boolean;
    FLinks: TObjectList<TTcpLink>;
    FRes: Integer;
    FQuality: Integer;
    FFPS: Single;
    FLastSize: Integer;
    FError: string;
    FLock: TCriticalSection;
    FVideoFiles: TStringList;
    FVideoFps: Integer;
    FVideoIdx: Integer;
    procedure SetError(const S: string);
    function BuildFrame(Seq, DataLen: Cardinal; Res: Integer;
      Payload: TMemoryStream): TMemoryStream;
    function NextVideoFrame: TMemoryStream;
  protected
    procedure Execute; override;
  public
    constructor Create(const APort: string; ARes, AQuality: Integer;
      AUseWinUsb: Boolean = False; AUseWifi: Boolean = False; ASuspended: Boolean = False);
    destructor Destroy; override;
    procedure SetVideo(const ADir: string; AFps: Integer);
    property FPS: Single read FFPS;
    property LastSize: Integer read FLastSize;
    function TakeError: string;
  end;

implementation

function CurrentCaptureRect: TRect;
var
  r: TRect;
begin
  Result := GCaptureRect;
  if (GCaptureHwnd <> 0) and IsWindow(GCaptureHwnd) and
    (not IsIconic(GCaptureHwnd)) then
  begin
    if GetClientRect(GCaptureHwnd, r) and (r.Right > 0) and (r.Bottom > 0) then
    begin
      MapWindowPoints(GCaptureHwnd, 0, r, 2);   // 客户区坐标 → 屏幕坐标
      GCaptureRect := r;                        // 记住最近一次有效矩形
      Result := r;
    end;
  end;
end;

constructor TStreamThread.Create(const APort: string; ARes, AQuality: Integer;
  AUseWinUsb, AUseWifi: Boolean; ASuspended: Boolean);
begin
  inherited Create(ASuspended);
  FreeOnTerminate := False;
  FPort := APort;
  FRes := ARes;
  FQuality := AQuality;
  FUseWinUsb := AUseWinUsb;
  FUseWifi := AUseWifi;
  FLinks := TObjectList<TTcpLink>.Create(True);
  FLock := TCriticalSection.Create;
end;

destructor TStreamThread.Destroy;
begin
  FLinks.Free;
  FLock.Free;
  FVideoFiles.Free;
  inherited;
end;

procedure TStreamThread.SetVideo(const ADir: string; AFps: Integer);
var
  sr: TSearchRec;
  dir: string;
  sl: TStringList;
begin
  if AFps < 1 then
    AFps := 12;
  FVideoFps := AFps;          // 先设帧率：线程一看到 FVideoFiles 非空就会用它（否则 1000 div 0）
  sl := TStringList.Create;
  try
    dir := IncludeTrailingPathDelimiter(ADir);
    if System.SysUtils.FindFirst(dir + 'f*.jpg', faAnyFile, sr) = 0 then
    begin
      repeat
        if (sr.Attr and faDirectory) = 0 then
          sl.Add(dir + sr.Name);
      until System.SysUtils.FindNext(sr) <> 0;
      System.SysUtils.FindClose(sr);
    end;
    sl.Sort;
    if FVideoFiles = nil then
      FVideoFiles := TStringList.Create;
    FVideoFiles.Assign(sl);
  finally
    sl.Free;
  end;
  FVideoIdx := 0;
end;

function TStreamThread.NextVideoFrame: TMemoryStream;
var
  fs: TFileStream;
begin
  Result := TMemoryStream.Create;
  if (FVideoFiles = nil) or (FVideoFiles.Count = 0) then
    Exit;
  if FVideoIdx >= FVideoFiles.Count then
    FVideoIdx := 0;
  fs := TFileStream.Create(FVideoFiles[FVideoIdx], fmOpenRead or fmShareDenyNone);
  try
    Result.CopyFrom(fs, 0);
  finally
    fs.Free;
  end;
  Result.Position := 0;
  Inc(FVideoIdx);
  if FVideoIdx >= FVideoFiles.Count then
    FVideoIdx := 0;
end;

procedure TStreamThread.SetError(const S: string);
begin
  FLock.Enter;
  try
    FError := S;
  finally
    FLock.Leave;
  end;
end;

function TStreamThread.TakeError: string;
begin
  FLock.Enter;
  try
    Result := FError;
    FError := '';
  finally
    FLock.Leave;
  end;
end;

function TStreamThread.BuildFrame(Seq, DataLen: Cardinal; Res: Integer;
  Payload: TMemoryStream): TMemoryStream;
var
  h: array[0..17] of Byte;
  i: Integer;
  v: Cardinal;
begin
  h[0] := Ord('F');
  h[1] := Ord('I');
  h[2] := Ord('S');
  h[3] := Ord('H');
  h[4] := 1;                                  // version
  h[5] := 1;                                  // type = JPEG
  h[6] := Byte(Res and $FF);
  h[7] := Byte((Res shr 8) and $FF);
  h[8] := Byte(Res and $FF);
  h[9] := Byte((Res shr 8) and $FF);
  v := Seq;
  for i := 0 to 3 do
    h[10 + i] := Byte((v shr (i * 8)) and $FF);
  v := DataLen;
  for i := 0 to 3 do
    h[14 + i] := Byte((v shr (i * 8)) and $FF);

  Result := TMemoryStream.Create;
  Result.WriteBuffer(h, SizeOf(h));
  Payload.Position := 0;
  Result.CopyFrom(Payload, Payload.Size);
  Result.Position := 0;
end;

procedure TStreamThread.Execute;
var
  sp: TSerialPort;
  usb: TWinUsbDevice;
  cur, nxt, pkt: TMemoryStream;
  seq: Cardinal;
  t0: Cardinal;
  tFrame: Cardinal;
  n0: Cardinal;
  i, j: Integer;
  ok, got: Boolean;
  r: TRect;
  devs: TWifiDeviceArray;
  link: TTcpLink;
begin
  sp := nil;
  usb := nil;
  cur := nil;
  try
    if FUseWifi then
    begin
      { 广播发现：给所有回应的设备都连上并推流（不需要选择） }
      devs := DiscoverWifiDevices(1500);
      if Length(devs) = 0 then
      begin
        SetError(T('未发现 WiFi 设备（广播没有回应）', 'No WiFi device found (no broadcast reply)'));
        Exit;
      end;
      for i := 0 to High(devs) do
      begin
        link := TTcpLink.Create;
        if link.Open(devs[i].IP, devs[i].Port, 3000) then
          FLinks.Add(link)
        else
          link.Free;
      end;
      if FLinks.Count = 0 then
      begin
        SetError(T('WiFi 设备连接失败', 'Failed to connect to WiFi device'));
        Exit;
      end;
    end
    else if FUseWinUsb then
    begin
      usb := TWinUsbDevice.Create;
      if not usb.Open(FISH_WINUSB_INTERFACE_GUID) then
      begin
        SetError(T('打开 WinUSB 设备失败: ', 'Failed to open WinUSB device: ') +
          usb.LastError);
        Exit;
      end;
    end
    else
    begin
      sp := TSerialPort.Create;
      if not sp.Open(FPort) then
      begin
        SetError(T('打开串口失败: ', 'Failed to open serial port: ') + FPort);
        Exit;
      end;
    end;

    seq := 0;
    tFrame := 0;
    r := CurrentCaptureRect;
    if FVideoFiles <> nil then
      cur := NextVideoFrame
    else
      cur := CaptureJpegRect(FRes, FQuality, r);
    t0 := GetTickCount;
    n0 := 0;

    while not Terminated do
    begin
      FLastSize := cur.Size;

      pkt := BuildFrame(seq, cur.Size, FRes, cur);
      try
        ok := True;
        if FUseWifi then
        begin
          for j := 0 to FLinks.Count - 1 do
            if not FLinks[j].Write(pkt.Memory^, pkt.Size) then
            begin
              ok := False;
              Break;
            end;
        end
        else if FUseWinUsb then
          ok := usb.Write(pkt.Memory^, pkt.Size)
        else
          ok := sp.Write(pkt.Memory^, pkt.Size);
        if not ok then
        begin
          SetError(T('写数据失败', 'Write failed'));
          Break;
        end;
      finally
        pkt.Free;
      end;
      Inc(seq);

      // 设备解码期间准备下一帧
      if FVideoFiles <> nil then
        nxt := NextVideoFrame
      else
      begin
        r := CurrentCaptureRect;
        nxt := CaptureJpegRect(FRes, FQuality, r);
      end;
      cur.Free;
      cur := nxt;

      if FVideoFiles <> nil then
      begin
        // 按视频帧率节拍发送（视频推流）
        if tFrame = 0 then
          tFrame := GetTickCount
        else
        begin
          if FVideoFps < 1 then
            FVideoFps := 12;
          while (not Terminated) and ((GetTickCount - tFrame) < Cardinal(1000 div FVideoFps)) do
            Sleep(5);
          tFrame := GetTickCount;
        end;
      end;

      if FUseWifi then
      begin
        { 每台设备都要回 ACK（0xA5） }
        for j := 0 to FLinks.Count - 1 do
        begin
          got := False;
          for i := 1 to 20 do
          begin
            if Terminated then
              Break;
            if FLinks[j].ReadAck(100) then
            begin
              got := True;
              Break;
            end;
          end;
          if Terminated then
            Break;
          if not got then
          begin
            SetError(T('WiFi 等待 ACK 超时', 'WiFi ACK timeout'));
            Break;
          end;
        end;
        if Terminated then
          Break;
      end
      else
      begin
        // 等 ACK（设备每处理完一帧回 1 字节 0xA5），期间可响应 Terminate
        for i := 1 to 20 do
        begin
          if Terminated then
            Break;
          if FUseWinUsb then
          begin
            if usb.ReadAck(100) then
              Break;
          end
          else
          begin
            if sp.ReadAck(100) then
              Break;
          end;
        end;
        if Terminated then
          Break;
      end;

      if (GetTickCount - t0) >= 1000 then
      begin
        FFPS := (seq - n0) * 1000.0 / (GetTickCount - t0);
        n0 := seq;
        t0 := GetTickCount;
      end;
    end;
  finally
    cur.Free;
    sp.Free;
    usb.Free;
  end;
end;

end.