unit FishSerial;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes;

type
  TSerialPort = class
  private
    FHandle: THandle;
    FPort: string;
  public
    constructor Create;
    destructor Destroy; override;
    function Open(const APort: string; ABaud: Cardinal = 115200): Boolean;
    procedure Close;
    function Opened: Boolean;
    function Write(const Buf; Count: Integer): Boolean;
    function ReadByte(out Value: Byte; TimeoutMs: Integer): Boolean;
    function ReadAck(TimeoutMs: Integer): Boolean;
    property Port: string read FPort;
  end;

implementation

constructor TSerialPort.Create;
begin
  inherited Create;
  FHandle := INVALID_HANDLE_VALUE;
end;

destructor TSerialPort.Destroy;
begin
  Close;
  inherited;
end;

function TSerialPort.Opened: Boolean;
begin
  Result := FHandle <> INVALID_HANDLE_VALUE;
end;

procedure TSerialPort.Close;
begin
  if FHandle <> INVALID_HANDLE_VALUE then
  begin
    CloseHandle(FHandle);
    FHandle := INVALID_HANDLE_VALUE;
  end;
end;

function TSerialPort.Open(const APort: string; ABaud: Cardinal): Boolean;
var
  dcb: TDCB;
  tos: TCommTimeouts;
  name: string;
begin
  Close;
  FPort := APort;
  name := '\\\\.\' + APort;
  FHandle := CreateFile(PChar(name), GENERIC_READ or GENERIC_WRITE,
    0, nil, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if FHandle = INVALID_HANDLE_VALUE then
    Exit(False);

  FillChar(dcb, SizeOf(dcb), 0);
  dcb.DCBlength := SizeOf(dcb);
  if not GetCommState(FHandle, dcb) then
  begin
    Close;
    Exit(False);
  end;

  dcb.BaudRate := ABaud;
  dcb.ByteSize := 8;
  dcb.Parity := NOPARITY;
  dcb.StopBits := ONESTOPBIT;
  dcb.Flags := dcb.Flags or $0001;   // fBinary
  if not SetCommState(FHandle, dcb) then
  begin
    Close;
    Exit(False);
  end;

  FillChar(tos, SizeOf(tos), 0);
  tos.ReadIntervalTimeout := 0;
  tos.ReadTotalTimeoutMultiplier := 0;
  tos.ReadTotalTimeoutConstant := 100;
  tos.WriteTotalTimeoutMultiplier := 0;
  tos.WriteTotalTimeoutConstant := 2000;
  SetCommTimeouts(FHandle, tos);
  PurgeComm(FHandle, PURGE_RXCLEAR or PURGE_TXCLEAR);
  Result := True;
end;

function TSerialPort.Write(const Buf; Count: Integer): Boolean;
var
  p: PByte;
  n, written: DWORD;
  left: Integer;
begin
  Result := False;
  if not Opened then
    Exit;
  p := @Buf;
  left := Count;
  while left > 0 do
  begin
    n := left;
    if not WriteFile(FHandle, p^, n, written, nil) then
      Exit;
    if written = 0 then
      Exit;
    Inc(p, written);
    Dec(left, Integer(written));
  end;
  Result := True;
end;

function TSerialPort.ReadByte(out Value: Byte; TimeoutMs: Integer): Boolean;
var
  n: DWORD;
  b: Byte;
  tos: TCommTimeouts;
begin
  Result := False;
  Value := 0;
  if not Opened then
    Exit;

  FillChar(tos, SizeOf(tos), 0);
  tos.ReadIntervalTimeout := 0;
  tos.ReadTotalTimeoutMultiplier := 0;
  tos.ReadTotalTimeoutConstant := TimeoutMs;
  tos.WriteTotalTimeoutMultiplier := 0;
  tos.WriteTotalTimeoutConstant := 2000;
  SetCommTimeouts(FHandle, tos);

  n := 0;
  if ReadFile(FHandle, b, 1, n, nil) then
  begin
    if n = 1 then
    begin
      Value := b;
      Result := True;
    end;
  end;
end;

function TSerialPort.ReadAck(TimeoutMs: Integer): Boolean;
var
  start: Cardinal;
  b: Byte;
begin
  Result := False;
  start := GetTickCount;
  while (GetTickCount - start) < Cardinal(TimeoutMs) do
  begin
    if ReadByte(b, 50) then
    begin
      if b = $A5 then
        Exit(True);
      // 其它字节是设备日志，跳过
    end;
  end;
end;

end.
