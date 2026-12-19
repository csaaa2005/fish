unit FishWinUsb;

interface

uses
  Winapi.Windows, System.SysUtils, FishLang;

const
  { 固件里 MS OS 2.0 描述符声明的 DeviceInterfaceGUID }
  FISH_WINUSB_INTERFACE_GUID: TGUID =
    '{5A3B2C1D-4E6F-4A7B-8C9D-0E1F2A3B4C5D}';

type
  TWinUsbDevice = class
  private
    FDeviceHandle: THandle;
    FInterface: THandle;
    FEvent: THandle;
    FPipeIn: Byte;
    FPipeOut: Byte;
    FLastError: string;
  public
    constructor Create;
    destructor Destroy; override;
    function Open(const AInterfaceGuid: TGUID): Boolean;
    procedure Close;
    function Opened: Boolean;
    function Write(const Buf; Count: Integer): Boolean;
    function ReadAck(TimeoutMs: Integer): Boolean;
    function ReadByte(out Value: Byte; TimeoutMs: Integer): Boolean;
    function ReadChunk(var Buffer; MaxLen, TimeoutMs: Integer): Integer;
    property LastError: string read FLastError;
  end;

implementation

const
  DIGCF_PRESENT         = $00000002;
  DIGCF_DEVICEINTERFACE = $00000010;
  PIPE_TRANSFER_TIMEOUT = 3;
  USBD_PIPE_TYPE_BULK   = 2;
  FILE_FLAG_OVERLAPPED  = $40000000;
  ERROR_IO_PENDING      = 997;

type
  TSpDeviceInfoData = record
    cbSize: DWORD;
    ClassGuid: TGUID;
    DevInst: DWORD;
    Reserved: ULONG_PTR;
  end;

  TSpDeviceInterfaceData = record
    cbSize: DWORD;
    InterfaceClassGuid: TGUID;
    Flags: DWORD;
    Reserved: ULONG_PTR;
  end;

  TSpDeviceInterfaceDetailDataW = packed record
    cbSize: DWORD;
    DevicePath: array[0..1023] of WideChar;
  end;

  TUsbInterfaceDescriptor = packed record
    bLength: Byte;
    bDescriptorType: Byte;
    bInterfaceNumber: Byte;
    bAlternateSetting: Byte;
    bNumEndpoints: Byte;
    bInterfaceClass: Byte;
    bInterfaceSubClass: Byte;
    bInterfaceProtocol: Byte;
    iInterface: Byte;
  end;

  { 与 C 的 WINUSB_PIPE_INFORMATION 内存布局一致（12 字节） }
  TWinUsbPipeInformation = packed record
    PipeType: DWORD;
    PipeId: Byte;
    Pad1: Byte;
    MaximumPacketSize: Word;
    Interval: Byte;
    Pad2: Byte;
    Pad3: Byte;
    Pad4: Byte;
  end;

function SetupDiGetClassDevsW(ClassGuid: PGUID; Enumerator: PWideChar;
  hwndParent: HWND; Flags: DWORD): THandle; stdcall; external 'setupapi.dll';
function SetupDiEnumDeviceInterfaces(DeviceInfoSet: THandle;
  DeviceInfoData: Pointer; InterfaceClassGuid: PGUID; MemberIndex: DWORD;
  DeviceInterfaceData: Pointer): BOOL; stdcall; external 'setupapi.dll';
function SetupDiGetDeviceInterfaceDetailW(DeviceInfoSet: THandle;
  DeviceInterfaceData: Pointer; DeviceInterfaceDetailData: Pointer;
  DeviceInterfaceDetailDataSize: DWORD; out RequiredSize: DWORD;
  DeviceInfoData: Pointer): BOOL; stdcall; external 'setupapi.dll';
function SetupDiDestroyDeviceInfoList(DeviceInfoSet: THandle): BOOL;
  stdcall; external 'setupapi.dll';

function WinUsb_Initialize(DeviceHandle: THandle;
  out InterfaceHandle: THandle): BOOL; stdcall; external 'winusb.dll';
function WinUsb_Free(InterfaceHandle: THandle): BOOL;
  stdcall; external 'winusb.dll';
function WinUsb_QueryInterfaceSettings(InterfaceHandle: THandle;
  AlternateInterfaceNumber: Byte;
  var UsbAltInterfaceDescriptor: TUsbInterfaceDescriptor): BOOL;
  stdcall; external 'winusb.dll';
function WinUsb_QueryPipe(InterfaceHandle: THandle;
  AlternateInterfaceNumber: Byte; PipeIndex: Byte;
  var PipeInformation: TWinUsbPipeInformation): BOOL;
  stdcall; external 'winusb.dll';
function WinUsb_SetPipePolicy(InterfaceHandle: THandle; PipeID: Byte;
  PolicyType: ULONG; PolicyValueLength: ULONG;
  PolicyValue: Pointer): BOOL; stdcall; external 'winusb.dll';
function WinUsb_WritePipe(InterfaceHandle: THandle; PipeID: Byte;
  Buffer: Pointer; Length: ULONG; out LengthTransferred: ULONG;
  Overlapped: Pointer): BOOL; stdcall; external 'winusb.dll';
function WinUsb_ReadPipe(InterfaceHandle: THandle; PipeID: Byte;
  Buffer: Pointer; Length: ULONG; out LengthTransferred: ULONG;
  Overlapped: Pointer): BOOL; stdcall; external 'winusb.dll';

function GetOverlappedResult(hFile: THandle; lpOverlapped: POverlapped;
  lpNumberOfBytesTransferred: PDWORD; bWait: BOOL): BOOL; stdcall;
  external 'kernel32.dll';
function CancelIoEx(hFile: THandle; lpOverlapped: POverlapped): BOOL;
  stdcall; external 'kernel32.dll';

constructor TWinUsbDevice.Create;
begin
  inherited;
  FDeviceHandle := INVALID_HANDLE_VALUE;
  FInterface := 0;
  FEvent := 0;
  FPipeIn := 0;
  FPipeOut := 0;
  FLastError := '';
end;

destructor TWinUsbDevice.Destroy;
begin
  Close;
  inherited;
end;

function TWinUsbDevice.Opened: Boolean;
begin
  Result := (FInterface <> 0) and (FDeviceHandle <> INVALID_HANDLE_VALUE);
end;

procedure TWinUsbDevice.Close;
begin
  if FInterface <> 0 then
  begin
    WinUsb_Free(FInterface);
    FInterface := 0;
  end;
  if FDeviceHandle <> INVALID_HANDLE_VALUE then
  begin
    CloseHandle(FDeviceHandle);
    FDeviceHandle := INVALID_HANDLE_VALUE;
  end;
  if FEvent <> 0 then
  begin
    CloseHandle(FEvent);
    FEvent := 0;
  end;
  FPipeIn := 0;
  FPipeOut := 0;
end;

function TWinUsbDevice.Open(const AInterfaceGuid: TGUID): Boolean;
var
  hDevInfo: THandle;
  idx: DWORD;
  iface: TSpDeviceInterfaceData;
  detail: TSpDeviceInterfaceDetailDataW;
  reqSize: DWORD;
  ifd: TUsbInterfaceDescriptor;
  pipe: TWinUsbPipeInformation;
  i: Integer;
  timeoutMs: ULONG;
  found: Boolean;
  err: DWORD;
begin
  Result := False;
  FLastError := '';
  Close;

  hDevInfo := SetupDiGetClassDevsW(@AInterfaceGuid, nil, 0,
    DIGCF_PRESENT or DIGCF_DEVICEINTERFACE);
  if hDevInfo = THandle(INVALID_HANDLE_VALUE) then
  begin
    FLastError := Format(T('SetupDiGetClassDevs 失败 (err %d)', 'SetupDiGetClassDevs failed (err %d)'), [GetLastError]);
    Exit;
  end;

  try
    found := False;
    idx := 0;
    FillChar(iface, SizeOf(iface), 0);
    iface.cbSize := SizeOf(iface);

    while (not found) and SetupDiEnumDeviceInterfaces(hDevInfo, nil,
      @AInterfaceGuid, idx, @iface) do
    begin
      Inc(idx);

      FillChar(detail, SizeOf(detail), 0);
      detail.cbSize := SizeOf(DWORD) + SizeOf(WideChar);   // Win32: 6
      reqSize := 0;

      if SetupDiGetDeviceInterfaceDetailW(hDevInfo, @iface, @detail,
        SizeOf(detail), reqSize, nil) then
      begin
        if FEvent = 0 then
          FEvent := CreateEvent(nil, True, False, nil);

        { 注意：WinUsb_Initialize 要求句柄带 FILE_FLAG_OVERLAPPED 打开，
          否则会失败（错误 6，无效句柄） }
        FDeviceHandle := CreateFileW(PWideChar(@detail.DevicePath[0]),
          GENERIC_READ or GENERIC_WRITE, FILE_SHARE_READ or FILE_SHARE_WRITE,
          nil, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL or FILE_FLAG_OVERLAPPED, 0);

        if FDeviceHandle <> INVALID_HANDLE_VALUE then
        begin
          if WinUsb_Initialize(FDeviceHandle, FInterface) then
          begin
            if WinUsb_QueryInterfaceSettings(FInterface, 0, ifd) then
            begin
              FPipeIn := 0;
              FPipeOut := 0;
              for i := 0 to Integer(ifd.bNumEndpoints) - 1 do
              begin
                if WinUsb_QueryPipe(FInterface, 0, Byte(i), pipe) then
                begin
                  if pipe.PipeType = USBD_PIPE_TYPE_BULK then
                  begin
                    if (pipe.PipeId and $80) <> 0 then
                      FPipeIn := pipe.PipeId
                    else
                      FPipeOut := pipe.PipeId;
                  end;
                end;
              end;

              if (FPipeIn <> 0) and (FPipeOut <> 0) then
              begin
                timeoutMs := 100;   // 读 1 字节 ACK 的单次超时
                WinUsb_SetPipePolicy(FInterface, FPipeIn,
                  PIPE_TRANSFER_TIMEOUT, SizeOf(timeoutMs), @timeoutMs);
                timeoutMs := 1000;  // 写整帧的超时
                WinUsb_SetPipePolicy(FInterface, FPipeOut,
                  PIPE_TRANSFER_TIMEOUT, SizeOf(timeoutMs), @timeoutMs);
                found := True;
              end
              else
                FLastError := Format(T('未找到 Bulk 管道 (in=%d out=%d, endpoints=%d)', 'No bulk pipes found (in=%d out=%d, endpoints=%d)'),
                  [FPipeIn, FPipeOut, ifd.bNumEndpoints]);
            end
            else
            begin
              err := GetLastError;
              FLastError := Format(T('WinUsb_QueryInterfaceSettings 失败 (err %d)', 'WinUsb_QueryInterfaceSettings failed (err %d)'), [err]);
            end;
          end
          else
          begin
            err := GetLastError;
            FLastError := Format(T('WinUsb_Initialize 失败 (err %d)', 'WinUsb_Initialize failed (err %d)'), [err]);
          end;
          if not found then
            Close;   // 关掉这次打开的句柄，继续找下一个
        end
        else
        begin
          err := GetLastError;
          FLastError := Format(T('CreateFile 失败 (err %d)', 'CreateFile failed (err %d)'), [err]);
        end;
      end
      else
      begin
        err := GetLastError;
        FLastError := Format(T('SetupDiGetDeviceInterfaceDetail 失败 (err %d)', 'SetupDiGetDeviceInterfaceDetail failed (err %d)'), [err]);
      end;
    end;

    Result := found;
    if not found then
    begin
      if idx = 0 then
        FLastError := T('没找到设备接口（设备可能不在 USB 模式）', 'No device interface found (device may not be in USB mode)')
      else if FLastError = '' then
        FLastError := T('设备接口存在但打开失败', 'Device interface exists but failed to open');
    end;
  finally
    SetupDiDestroyDeviceInfoList(hDevInfo);
  end;
end;

function TWinUsbDevice.Write(const Buf; Count: Integer): Boolean;
var
  n: ULONG;
  ov: TOverlapped;
begin
  Result := False;
  if not Opened then
    Exit;

  FillChar(ov, SizeOf(ov), 0);
  ov.hEvent := FEvent;
  ResetEvent(FEvent);

  n := 0;
  if WinUsb_WritePipe(FInterface, FPipeOut, @Buf, ULONG(Count), n, @ov) then
    Result := (Integer(n) = Count)
  else if GetLastError = ERROR_IO_PENDING then
  begin
    if WaitForSingleObject(FEvent, 1000) = WAIT_OBJECT_0 then
    begin
      if GetOverlappedResult(FDeviceHandle, @ov, @n, False) then
        Result := (Integer(n) = Count);
    end
    else
    begin
      CancelIoEx(FDeviceHandle, @ov);
      GetOverlappedResult(FDeviceHandle, @ov, @n, True);
    end;
  end;
end;

function TWinUsbDevice.ReadChunk(var Buffer; MaxLen, TimeoutMs: Integer): Integer;
var
  n: ULONG;
  ov: TOverlapped;
  start: Cardinal;
begin
  Result := 0;
  if not Opened then
    Exit;
  start := GetTickCount;
  while (GetTickCount - start) < Cardinal(TimeoutMs) do
  begin
    FillChar(ov, SizeOf(ov), 0);
    ov.hEvent := FEvent;
    ResetEvent(FEvent);
    n := 0;
    if WinUsb_ReadPipe(FInterface, FPipeIn, @Buffer, MaxLen, n, @ov) then
    begin
      if n > 0 then
      begin
        Result := n;
        Exit;
      end;
    end
    else if GetLastError = ERROR_IO_PENDING then
    begin
      if WaitForSingleObject(FEvent, 200) = WAIT_OBJECT_0 then
      begin
        if GetOverlappedResult(FDeviceHandle, @ov, @n, False) then
          if n > 0 then
          begin
            Result := n;
            Exit;
          end;
      end
      else
      begin
        CancelIoEx(FDeviceHandle, @ov);
        GetOverlappedResult(FDeviceHandle, @ov, @n, True);
      end;
    end;
  end;
end;
function TWinUsbDevice.ReadByte(out Value: Byte; TimeoutMs: Integer): Boolean;
var
  n: ULONG;
  ov: TOverlapped;
  start: Cardinal;
begin
  Result := False;
  Value := 0;
  if not Opened then
    Exit;

  start := GetTickCount;
  while (GetTickCount - start) < Cardinal(TimeoutMs) do
  begin
    FillChar(ov, SizeOf(ov), 0);
    ov.hEvent := FEvent;
    ResetEvent(FEvent);

    n := 0;
    if WinUsb_ReadPipe(FInterface, FPipeIn, @Value, 1, n, @ov) then
    begin
      if n = 1 then
        Exit(True);
    end
    else if GetLastError = ERROR_IO_PENDING then
    begin
      { 等够管道超时（100ms）再多留一点，避免 OVERLAPPED 还挂起就被下一轮覆盖 }
      if WaitForSingleObject(FEvent, 200) = WAIT_OBJECT_0 then
      begin
        if GetOverlappedResult(FDeviceHandle, @ov, @n, False) then
          if n = 1 then
            Exit(True);
      end
      else
      begin
        { 取消并等这次读真正结束，绝不让挂起的 I/O 引用栈上的 OVERLAPPED/缓冲区 }
        CancelIoEx(FDeviceHandle, @ov);
        GetOverlappedResult(FDeviceHandle, @ov, @n, True);
      end;
    end;
  end;
end;

function TWinUsbDevice.ReadAck(TimeoutMs: Integer): Boolean;
var
  b: Byte;
  n: ULONG;
  ov: TOverlapped;
  start: Cardinal;
begin
  Result := False;
  if not Opened then
    Exit;

  start := GetTickCount;
  while (GetTickCount - start) < Cardinal(TimeoutMs) do
  begin
    FillChar(ov, SizeOf(ov), 0);
    ov.hEvent := FEvent;
    ResetEvent(FEvent);

    n := 0;
    if WinUsb_ReadPipe(FInterface, FPipeIn, @b, 1, n, @ov) then
    begin
      if (n = 1) and (b = $A5) then
        Exit(True);
    end
    else if GetLastError = ERROR_IO_PENDING then
    begin
      if WaitForSingleObject(FEvent, 200) = WAIT_OBJECT_0 then
      begin
        if GetOverlappedResult(FDeviceHandle, @ov, @n, False) then
          if (n = 1) and (b = $A5) then
            Exit(True);
      end
      else
      begin
        CancelIoEx(FDeviceHandle, @ov);
        GetOverlappedResult(FDeviceHandle, @ov, @n, True);
      end;
    end;
  end;
end;

end.
