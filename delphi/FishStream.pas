unit FishStream;

interface

uses
  System.SysUtils, System.Classes, System.SyncObjs,
  FishSerial, FishWinUsb, FishCapture;

var
  { 区域抓屏的左上角（由主窗口的抓取框位置更新） }
  GCaptureX: Integer = 0;
  GCaptureY: Integer = 0;

type
  TStreamThread = class(TThread)
  private
    FPort: string;
    FUseWinUsb: Boolean;
    FRes: Integer;
    FQuality: Integer;
    FFull: Boolean;
    FFPS: Single;
    FLastSize: Integer;
    FError: string;
    FLock: TCriticalSection;
    procedure SetError(const S: string);
    function BuildFrame(Seq, DataLen: Cardinal; Res: Integer;
      Payload: TMemoryStream): TMemoryStream;
  protected
    procedure Execute; override;
  public
    constructor Create(const APort: string; ARes, AQuality: Integer;
      AFull: Boolean; AUseWinUsb: Boolean = False);
    destructor Destroy; override;
    property FPS: Single read FFPS;
    property LastSize: Integer read FLastSize;
    function TakeError: string;
  end;

implementation

constructor TStreamThread.Create(const APort: string; ARes, AQuality: Integer;
  AFull: Boolean; AUseWinUsb: Boolean);
begin
  inherited Create(False);
  FreeOnTerminate := False;
  FPort := APort;
  FRes := ARes;
  FQuality := AQuality;
  FFull := AFull;
  FUseWinUsb := AUseWinUsb;
  FLock := TCriticalSection.Create;
end;

destructor TStreamThread.Destroy;
begin
  FLock.Free;
  inherited;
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
  n0: Cardinal;
  i: Integer;
  ok: Boolean;
begin
  sp := nil;
  usb := nil;
  cur := nil;
  try
    if FUseWinUsb then
    begin
      usb := TWinUsbDevice.Create;
      if not usb.Open(FISH_WINUSB_INTERFACE_GUID) then
      begin
        SetError('打开 WinUSB 设备失败: ' + usb.LastError);
        Exit;
      end;
    end
    else
    begin
      sp := TSerialPort.Create;
      if not sp.Open(FPort) then
      begin
        SetError('打开串口失败: ' + FPort);
        Exit;
      end;
    end;

    seq := 0;
    cur := CaptureJpeg(FRes, FFull, FQuality, GCaptureX, GCaptureY);
    t0 := GetTickCount;
    n0 := 0;

    while not Terminated do
    begin
      FLastSize := cur.Size;

      pkt := BuildFrame(seq, cur.Size, FRes, cur);
      try
        if FUseWinUsb then
          ok := usb.Write(pkt.Memory^, pkt.Size)
        else
          ok := sp.Write(pkt.Memory^, pkt.Size);
        if not ok then
        begin
          SetError('写数据失败');
          Break;
        end;
      finally
        pkt.Free;
      end;
      Inc(seq);

      // 设备解码期间准备下一帧
      nxt := CaptureJpeg(FRes, FFull, FQuality, GCaptureX, GCaptureY);
      cur.Free;
      cur := nxt;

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
