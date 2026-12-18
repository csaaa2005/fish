unit FishNet;

interface

uses
  Winapi.Windows, Winapi.Winsock2, System.SysUtils;

type
  TWifiDevice = record
    Name: string;
    IP: string;
    Port: Integer;
    FWVersion: string;
  end;
  TWifiDeviceArray = array of TWifiDevice;

{ 广播发现：UDP 发 "FISH_DISCOVER" 到 255.255.255.255:7000，
  收集 WaitMs 内的 "FISHDEV <name> <ip> <port>" 回应 }
function DiscoverWifiDevices(WaitMs: Integer): TWifiDeviceArray;

type
  TTcpLink = class
  private
    FSocket: TSocket;
    FIP: string;
    FPort: Integer;
  public
    constructor Create;
    destructor Destroy; override;
    function Open(const AIP: string; APort: Integer; TimeoutMs: Integer): Boolean;
    procedure Close;
    function Write(const Buf; Count: Integer): Boolean;
    function ReadAck(TimeoutMs: Integer): Boolean;
    property IP: string read FIP;
    property Port: Integer read FPort;
  end;

implementation

const
  NET_DISCOVERY_PORT = 7000;

var
  GWsaReady: Boolean = False;

function EnsureWinsock: Boolean;
var
  wsa: TWSAData;
begin
  if GWsaReady then
    Exit(True);
  GWsaReady := WSAStartup($0202, wsa) = 0;
  Result := GWsaReady;
end;

procedure AddFd(var FD: TFdSet; S: TSocket);
begin
  if FD.fd_count < FD_SETSIZE then
  begin
    FD.fd_array[FD.fd_count] := S;
    Inc(FD.fd_count);
  end;
end;

function WordAt(const S: string; Index: Integer): string;
var
  i, n, start: Integer;
begin
  Result := '';
  n := 0;
  i := 1;
  while i <= Length(S) do
  begin
    while (i <= Length(S)) and (S[i] <= ' ') do
      Inc(i);
    if i > Length(S) then
      Break;
    start := i;
    while (i <= Length(S)) and (S[i] > ' ') do
      Inc(i);
    if n = Index then
    begin
      Result := Copy(S, start, i - start);
      Exit;
    end;
    Inc(n);
  end;
end;

function DiscoverWifiDevices(WaitMs: Integer): TWifiDeviceArray;
var
  s: TSocket;
  sa: TSockAddr;
  sin: TSockAddrIn;
  from: TSockAddr;
  fromSin: TSockAddrIn;
  fromLen: Integer;
  buf: array[0..511] of AnsiChar;
  n: Integer;
  t0: Cardinal;
  fd: TFdSet;
  tv: TTimeVal;
  opt: Integer;
  txt: string;
  name, ip, fwv: string;
  port: Integer;
  msg: RawByteString;

  procedure AddDevice(const AName, AIP: string; APort: Integer; const AFW: string);
  var
    j: Integer;
  begin
    for j := 0 to High(Result) do
      if (Result[j].IP = AIP) and (Result[j].Port = APort) then
        Exit;
    SetLength(Result, Length(Result) + 1);
    Result[High(Result)].Name := AName;
    Result[High(Result)].IP := AIP;
    Result[High(Result)].Port := APort;
    Result[High(Result)].FWVersion := AFW;
  end;

begin
  SetLength(Result, 0);
  if not EnsureWinsock then
    Exit;

  s := socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if s = INVALID_SOCKET then
    Exit;
  try
    opt := 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, MarshaledAString(@opt), SizeOf(opt));
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, MarshaledAString(@opt), SizeOf(opt));

    FillChar(sin, SizeOf(sin), 0);
    sin.sin_family := AF_INET;
    sin.sin_port := htons(NET_DISCOVERY_PORT);
    sin.sin_addr.S_addr := inet_addr('255.255.255.255');
    FillChar(sa, SizeOf(sa), 0);
    Move(sin, sa, SizeOf(sa));

    msg := 'FISH_DISCOVER'#10;
    sendto(s, msg[1], Length(msg), 0, @sa, SizeOf(sa));

    t0 := GetTickCount;
    while (GetTickCount - t0) < Cardinal(WaitMs) do
    begin
      FD_ZERO(fd);
      AddFd(fd, s);
      tv.tv_sec := 0;
      tv.tv_usec := 100000;
      if select(0, @fd, nil, nil, @tv) > 0 then
      begin
        fromLen := SizeOf(from);
        FillChar(buf, SizeOf(buf), 0);
        FillChar(from, SizeOf(from), 0);
        n := recvfrom(s, buf, SizeOf(buf) - 1, 0, from, fromLen);
        if n > 0 then
        begin
          buf[n] := #0;
          txt := string(AnsiString(PAnsiChar(@buf[0])));
          if WordAt(txt, 0) = 'FISHDEV' then
          begin
            name := WordAt(txt, 1);
            ip := WordAt(txt, 2);
            port := StrToIntDef(WordAt(txt, 3), 0);
            fwv := WordAt(txt, 4);
            if (ip = '') or (ip = '0.0.0.0') then
            begin
              Move(from, fromSin, SizeOf(fromSin));
              ip := string(AnsiString(PAnsiChar(inet_ntoa(fromSin.sin_addr))));
            end;
            if (port > 0) and (port < 65536) then
              AddDevice(name, ip, port, fwv);
          end;
        end;
      end;
    end;
  finally
    closesocket(s);
  end;
end;

{ ---------------- TCP ---------------- }

constructor TTcpLink.Create;
begin
  inherited;
  FSocket := INVALID_SOCKET;
  FIP := '';
  FPort := 0;
end;

destructor TTcpLink.Destroy;
begin
  Close;
  inherited;
end;

procedure TTcpLink.Close;
begin
  if FSocket <> INVALID_SOCKET then
  begin
    closesocket(FSocket);
    FSocket := INVALID_SOCKET;
  end;
end;

function TTcpLink.Open(const AIP: string; APort: Integer; TimeoutMs: Integer): Boolean;
var
  sin: TSockAddrIn;
  sa: TSockAddr;
  r: Integer;
  fd: TFdSet;
  wr: TFdSet;
  tv: TTimeVal;
  t0: Cardinal;
  nonblock: u_long;
begin
  Result := False;
  FIP := AIP;
  FPort := APort;
  if not EnsureWinsock then
    Exit;

  FSocket := socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if FSocket = INVALID_SOCKET then
    Exit;

  FillChar(sin, SizeOf(sin), 0);
  sin.sin_family := AF_INET;
  sin.sin_port := htons(APort);
  sin.sin_addr.S_addr := inet_addr(PAnsiChar(AnsiString(AIP)));
  FillChar(sa, SizeOf(sa), 0);
  Move(sin, sa, SizeOf(sa));

  nonblock := 1;
  ioctlsocket(FSocket, FIONBIO, nonblock);

  r := Winapi.Winsock2.connect(FSocket, sa, SizeOf(sa));
  if r <> 0 then
  begin
    if WSAGetLastError <> WSAEWOULDBLOCK then
    begin
      Close;
      Exit;
    end;
    t0 := GetTickCount;
    repeat
      FD_ZERO(wr);
      AddFd(wr, FSocket);
      FD_ZERO(fd);
      AddFd(fd, FSocket);
      tv.tv_sec := 0;
      tv.tv_usec := 100000;
      r := select(0, @fd, @wr, nil, @tv);
      if r > 0 then
      begin
        if FD_ISSET(FSocket, fd) then
        begin
          Close;
          Exit;
        end;
        if FD_ISSET(FSocket, wr) then
          Break;
      end;
      if (GetTickCount - t0) >= Cardinal(TimeoutMs) then
      begin
        Close;
        Exit;
      end;
    until False;
  end;

  nonblock := 0;
  ioctlsocket(FSocket, FIONBIO, nonblock);
  Result := True;
end;

function TTcpLink.Write(const Buf; Count: Integer): Boolean;
var
  p: PAnsiChar;
  n, sent: Integer;
begin
  Result := False;
  if FSocket = INVALID_SOCKET then
    Exit;
  p := @Buf;
  sent := 0;
  while sent < Count do
  begin
    n := send(FSocket, p^, Count - sent, 0);
    if n <= 0 then
      Exit;
    Inc(sent, n);
    Inc(p, n);
  end;
  Result := True;
end;

function TTcpLink.ReadAck(TimeoutMs: Integer): Boolean;
var
  fd: TFdSet;
  tv: TTimeVal;
  b: Byte;
  n: Integer;
  t0: Cardinal;
begin
  Result := False;
  if FSocket = INVALID_SOCKET then
    Exit;

  t0 := GetTickCount;
  while (GetTickCount - t0) < Cardinal(TimeoutMs) do
  begin
    FD_ZERO(fd);
    AddFd(fd, FSocket);
    tv.tv_sec := 0;
    tv.tv_usec := 100000;
    if select(0, @fd, nil, nil, @tv) > 0 then
    begin
      n := recv(FSocket, b, 1, 0);
      if n = 1 then
      begin
        if b = $A5 then
        begin
          Result := True;
          Exit;
        end;
      end
      else if n <= 0 then
        Exit;
    end;
  end;
end;

end.
