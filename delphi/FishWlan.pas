unit FishWlan;

interface

uses
  Winapi.Windows, System.SysUtils;

type
  TWlanAp = record
    SsidRaw: RawByteString;   // AP 广播的原始 SSID 字节（UTF-8 / GBK 都原样保留）
    Quality: Integer;         // 0..100 信号质量
  end;
  TWlanApArray = array of TWlanAp;

{ 枚举 Windows 当前可见的 WiFi（WLAN API），按信号质量从高到低排序 }
function WlanEnumSsids(out Aps: TWlanApArray): Boolean;

implementation

const
  WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_ADHOC_PROFILES = $00000001;
  WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_MANUAL_HIDDEN_PROFILES = $00000002;

type
  TWlanSsid = packed record
    Len: ULONG;
    Ssid: array[0..31] of Byte;
  end;

  TWlanInterfaceInfo = packed record
    InterfaceGuid: TGUID;
    Description: array[0..255] of WideChar;
    State: Integer;
  end;

  TWlanInterfaceInfoList = packed record
    NumberOfItems: DWORD;
    Index: DWORD;
    InterfaceInfo: array[0..0] of TWlanInterfaceInfo;
  end;
  PWlanInterfaceInfoList = ^TWlanInterfaceInfoList;

  TWlanAvailableNetwork = packed record
    ProfileName: array[0..255] of WideChar;
    Ssid: TWlanSsid;
    BssType: Integer;
    NumberOfBssids: ULONG;
    NetworkConnectable: BOOL;
    NotConnectableReason: ULONG;
    NumberOfPhyTypes: ULONG;
    PhyTypes: array[0..7] of Integer;
    MorePhyTypes: BOOL;
    SignalQuality: ULONG;
    SecurityEnabled: BOOL;
    DefaultAuthAlgorithm: Integer;
    DefaultCipherAlgorithm: Integer;
    Flags: ULONG;
    Reserved: ULONG;
  end;

  TWlanAvailableNetworkList = packed record
    NumberOfItems: DWORD;
    Index: DWORD;
    Network: array[0..0] of TWlanAvailableNetwork;
  end;
  PWlanAvailableNetworkList = ^TWlanAvailableNetworkList;

function WlanOpenHandle(dwClientVersion: DWORD; pReserved: Pointer;
  pdwNegotiatedVersion: PDWORD; out phClientHandle: THandle): DWORD;
  stdcall; external 'wlanapi.dll';
function WlanCloseHandle(hClientHandle: THandle; pReserved: Pointer): DWORD;
  stdcall; external 'wlanapi.dll';
function WlanEnumInterfaces(hClientHandle: THandle; pReserved: Pointer;
  ppInterfaceList: PPointer): DWORD; stdcall; external 'wlanapi.dll';
function WlanGetAvailableNetworkList(hClientHandle: THandle;
  pInterfaceGuid: PGUID; dwFlags: DWORD; pReserved: Pointer;
  ppAvailableNetworkList: PPointer): DWORD; stdcall; external 'wlanapi.dll';
function WlanScan(hClientHandle: THandle; pInterfaceGuid: PGUID;
  pDot11Ssid: Pointer; pIeData: Pointer; pReserved: Pointer): DWORD;
  stdcall; external 'wlanapi.dll';
procedure WlanFreeMemory(pMemory: Pointer); stdcall; external 'wlanapi.dll';

function SameRaw(const A, B: RawByteString): Boolean;
begin
  Result := (Length(A) = Length(B)) and
    ((Length(A) = 0) or CompareMem(PAnsiChar(A), PAnsiChar(B), Length(A)));
end;

function WlanEnumSsids(out Aps: TWlanApArray): Boolean;
var
  hClient: THandle;
  negVer: DWORD;
  pIfList: Pointer;
  pifs: PWlanInterfaceInfoList;
  i, j, k, attempt: Integer;
  pAv: Pointer;
  avList: PWlanAvailableNetworkList;
  raw: RawByteString;
  q: Integer;
  found: Boolean;
  tmp: TWlanAp;
begin
  Result := False;
  SetLength(Aps, 0);

  if WlanOpenHandle(2, nil, @negVer, hClient) <> 0 then
    Exit;
  try
    pIfList := nil;
    if WlanEnumInterfaces(hClient, nil, @pIfList) <> 0 then
      Exit;
    if pIfList = nil then
      Exit;
    try
      pifs := pIfList;

      { 先触发一次扫描（异步），然后轮询列表直到拿到结果（最多约 6 秒） }
      for i := 0 to Integer(pifs^.NumberOfItems) - 1 do
        WlanScan(hClient, @pifs^.InterfaceInfo[i].InterfaceGuid, nil, nil, nil);

      for attempt := 1 to 12 do
      begin
        Sleep(500);

        for i := 0 to Integer(pifs^.NumberOfItems) - 1 do
        begin
          pAv := nil;
          if WlanGetAvailableNetworkList(hClient,
            @pifs^.InterfaceInfo[i].InterfaceGuid,
            WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_ADHOC_PROFILES or
            WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_MANUAL_HIDDEN_PROFILES,
            nil, @pAv) = 0 then
          begin
            try
              if pAv <> nil then
              begin
                avList := pAv;
                for j := 0 to Integer(avList^.NumberOfItems) - 1 do
                begin
                  if (avList^.Network[j].Ssid.Len = 0) or
                     (avList^.Network[j].Ssid.Len > 32) then
                    Continue;
                  SetLength(raw, avList^.Network[j].Ssid.Len);
                  Move(avList^.Network[j].Ssid.Ssid[0], raw[1], Length(raw));
                  q := Integer(avList^.Network[j].SignalQuality);

                  found := False;
                  for k := 0 to High(Aps) do
                    if SameRaw(Aps[k].SsidRaw, raw) then
                    begin
                      found := True;
                      if q > Aps[k].Quality then
                        Aps[k].Quality := q;
                      Break;
                    end;
                  if not found then
                  begin
                    tmp.SsidRaw := raw;
                    tmp.Quality := q;
                    SetLength(Aps, Length(Aps) + 1);
                    Aps[High(Aps)] := tmp;
                  end;
                end;
              end;
            finally
              if pAv <> nil then
                WlanFreeMemory(pAv);
            end;
          end;
        end;

        if Length(Aps) > 0 then
          Break;
      end;
    finally
      WlanFreeMemory(pIfList);
    end;
    Result := True;
  finally
    WlanCloseHandle(hClient, nil);
  end;

  { 按信号质量从高到低排序 }
  for i := 1 to High(Aps) do
  begin
    tmp := Aps[i];
    j := i - 1;
    while (j >= 0) and (Aps[j].Quality < tmp.Quality) do
    begin
      Aps[j + 1] := Aps[j];
      Dec(j);
    end;
    Aps[j + 1] := tmp;
  end;
end;

end.
