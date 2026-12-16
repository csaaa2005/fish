unit FishPCMain;

interface

uses
  Winapi.Windows, Winapi.Messages, Winapi.WinInet, Winapi.MultiMon,
  System.SysUtils, System.Types, System.Classes, System.StrUtils, System.Win.Registry,
  System.IniFiles,
  Vcl.Graphics, Vcl.Controls, Vcl.Forms, Vcl.Dialogs, Vcl.StdCtrls,
  Vcl.ExtCtrls, Vcl.ComCtrls, Vcl.Menus,
  FishStream, FishFrame, FishCapture, FishLang, FishSerial, FishWinUsb;

const
  APP_TITLE = 'Fish 副屏';
  APP_VERSION = '0.1.0';
  // 版本检查地址：返回 JSON，例如
  //   {"version": "0.2.0", "url": "https://.../download", "notes": "更新说明"}
  // 留空则点击“检测版本升级”只提示当前版本
  UPDATE_URL = '';

  // 截屏方式
  CAPMODE_LAST   = 0;   // 按上次保存的位置（240×240）
  CAPMODE_REGION = 1;   // 按 240×240，鼠标点位置
  CAPMODE_WINDOW = 2;   // 按窗口，鼠标选窗口
  CAPMODE_SCREEN = 3;   // 按屏幕，鼠标选显示器

type
  TFormMain = class(TForm)
  private
    FStream: TStreamThread;
    FFrame: TCaptureFrame;
    { 上次截屏状态（"按上次保存截屏"用） }
    FHasLast: Boolean;
    FLastMode: Integer;
    FLastRect: TRect;
    FLastClass: string;
    FLastTitle: string;
    FPicking: Boolean;
    FPickKind: Integer;
    FPickTarget: HWND;
    FPickButtonWasDown: Boolean;
    FPickTimer: TTimer;
    FEscTimer: TTimer;
    FEscWasDown: Boolean;
    FTray: TTrayIcon;
    FPM: TPopupMenu;
    FTimer: TTimer;
    FExiting: Boolean;

    FcbConn: TComboBox;
    FcbPort: TComboBox;
    FbtnRefresh: TButton;
    FcbMode: TComboBox;
    FcbRes: TComboBox;
    FedQuality: TEdit;
    FbtnStream: TButton;
    FchkHide: TCheckBox;
    FchkStretch: TCheckBox;
    FlblStatus: TLabel;
    FlblVersion: TLabel;
    FbtnUpdate: TButton;
    FStatusBar: TStatusBar;
    FcbWifiSsid: TComboBox;
    FEdWifiPass: TEdit;
    FbtnWifi: TButton;
    FbtnWifiScan: TButton;
    { 扫描列表中每个 SSID 的原始字节（发配置时原样回传给设备） }
    FWifiRaw: array of RawByteString;

    procedure BuildUI;
    procedure InitTray;
    procedure RefreshPorts;
    procedure ShowMain;
    procedure SetDoubleBufferedRec(Ctrl: TWinControl);
    function ValidateStart: Boolean;
    procedure CreateStream;
    procedure StartStream;
    procedure StartPick(AKind: Integer);
    procedure PickTimer(Sender: TObject);
    procedure EscTimer(Sender: TObject);
    procedure FinishPick;
    procedure CancelPick;
    procedure SaveCapturePos;
    procedure SaveLastState(AMode: Integer; const R: TRect;
      const AClass, ATitle: string);
    procedure LoadCapturePos;
    procedure SaveSettings;
    procedure LoadSettings;
    procedure LoadLanguage;
    procedure StopStream;

    procedure FormCloseQuery(Sender: TObject; var CanClose: Boolean);
    procedure FormResize(Sender: TObject);
    procedure FormDestroy(Sender: TObject);
    procedure TimerTimer(Sender: TObject);
    procedure ConnChange(Sender: TObject);
    procedure StretchChange(Sender: TObject);
    procedure FormMouseWheel(Sender: TObject; Shift: TShiftState;
      WheelDelta: Integer; MousePos: TPoint; var Handled: Boolean);
    procedure BtnRefreshClick(Sender: TObject);
    procedure BtnStreamClick(Sender: TObject);
    procedure BtnUpdateClick(Sender: TObject);
    procedure BtnWifiClick(Sender: TObject);
    procedure BtnWifiScanClick(Sender: TObject);
    function SendCfgAndRead(const Payload: RawByteString; WaitResponse: Boolean;
      out Resp: RawByteString): Boolean;
    procedure MenuShowClick(Sender: TObject);
    procedure MenuToggleClick(Sender: TObject);
    procedure MenuExitClick(Sender: TObject);
    procedure TrayDblClick(Sender: TObject);
  public
    constructor Create(AOwner: TComponent); override;
  end;

var
  FormMain: TFormMain;

implementation

{$R *.dfm}

{ ---------------- 简易 HTTP GET（WinInet） ---------------- }
function HttpGetText(const URL: string; out Content: string): Boolean;
var
  hInet, hUrl: HINTERNET;
  buf: array[0..8191] of Byte;
  n: DWORD;
  s: TBytes;
  t: DWORD;
begin
  Result := False;
  Content := '';
  hInet := InternetOpen('FishPC', INTERNET_OPEN_TYPE_PRECONFIG, nil, nil, 0);
  if hInet = nil then
    Exit;
  try
    t := 5000;
    InternetSetOption(hInet, INTERNET_OPTION_CONNECT_TIMEOUT, @t, SizeOf(t));
    InternetSetOption(hInet, INTERNET_OPTION_RECEIVE_TIMEOUT, @t, SizeOf(t));
    InternetSetOption(hInet, INTERNET_OPTION_SEND_TIMEOUT, @t, SizeOf(t));

    hUrl := InternetOpenUrl(hInet, PChar(URL), nil, 0,
      INTERNET_FLAG_RELOAD or INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if hUrl = nil then
      Exit;
    try
      while InternetReadFile(hUrl, @buf[0], SizeOf(buf), n) and (n > 0) do
      begin
        SetLength(s, Length(s) + Integer(n));
        Move(buf[0], s[Length(s) - Integer(n)], n);
      end;
      Content := TEncoding.UTF8.GetString(s);
      Result := True;
    finally
      InternetCloseHandle(hUrl);
    end;
  finally
    InternetCloseHandle(hInet);
  end;
end;

{ 从 JSON 文本里取一个字符串字段（简易解析） }
function JsonStringValue(const Json, Key: string): string;
var
  p, q: Integer;
  search: string;
begin
  Result := '';
  search := '"' + Key + '"';
  p := Pos(search, Json);
  if p = 0 then
    Exit;
  q := PosEx(':', Json, p + Length(search));
  if q = 0 then
    Exit;
  q := PosEx('"', Json, q + 1);
  if q = 0 then
    Exit;
  p := PosEx('"', Json, q + 1);
  if p = 0 then
    Exit;
  Result := Copy(Json, q + 1, p - q - 1);
end;

function VersionCmp(const A, B: string): Integer;
var
  sa, sb: string;
  pa, pb, va, vb: Integer;
begin
  sa := A;
  sb := B;
  while (sa <> '') or (sb <> '') do
  begin
    pa := Pos('.', sa);
    if pa = 0 then
    begin
      va := StrToIntDef(sa, 0);
      sa := '';
    end
    else
    begin
      va := StrToIntDef(Copy(sa, 1, pa - 1), 0);
      Delete(sa, 1, pa);
    end;
    pb := Pos('.', sb);
    if pb = 0 then
    begin
      vb := StrToIntDef(sb, 0);
      sb := '';
    end
    else
    begin
      vb := StrToIntDef(Copy(sb, 1, pb - 1), 0);
      Delete(sb, 1, pb);
    end;
    if va <> vb then
    begin
      Result := va - vb;
      Exit;
    end;
  end;
  Result := 0;
end;

{ ---------------- 窗体 ---------------- }
constructor TFormMain.Create(AOwner: TComponent);
begin
  inherited Create(AOwner);

  OnCloseQuery := FormCloseQuery;
  OnResize := FormResize;
  OnDestroy := FormDestroy;
  OnMouseWheel := FormMouseWheel;

  LoadLanguage;   // 语言要在建界面前读（字体/标题/菜单都用 T() 翻译）
  BuildUI;
  LoadSettings;
  InitTray;

  { 抓取框：区域模式下显示，鼠标按住红框拖动定位 }
  FFrame := TCaptureFrame.Create(Self);
  FFrame.Left := 80;
  FFrame.Top := 80;
  LoadCapturePos;      // 恢复上次保存的抓取位置（红框开始时不显示）

  { 取位置用的定时器：让红框跟着鼠标走、检测左键点击 }
  FPickTimer := TTimer.Create(Self);
  FPickTimer.Interval := 15;
  FPickTimer.Enabled := False;
  FPickTimer.OnTimer := PickTimer;

  { Esc：取位置 / 截屏中随时按 Esc → 停止并显示主界面 }
  FEscTimer := TTimer.Create(Self);
  FEscTimer.Interval := 50;
  FEscTimer.Enabled := True;
  FEscTimer.OnTimer := EscTimer;

  FTimer := TTimer.Create(Self);
  FTimer.Interval := 300;
  FTimer.OnTimer := TimerTimer;

  RefreshPorts;
  FTimer.Enabled := True;
end;

procedure TFormMain.BuildUI;
var
  lbl: TLabel;
  gb: TGroupBox;
begin
  Caption := T(APP_TITLE, 'Fish Display');
  Font.Name := 'Microsoft YaHei';
  Font.Size := 9;
  BorderStyle := bsSingle;
  BorderIcons := BorderIcons - [biMaximize];
  Position := poScreenCenter;

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Caption := T('设备', 'Device');
  lbl.Left := 12;
  lbl.Top := 14;

  FcbPort := TComboBox.Create(Self);
  FcbPort.Parent := Self;
  FcbPort.Left := 12;
  FcbPort.Top := 32;
  FcbPort.Width := 200;

  FbtnRefresh := TButton.Create(Self);
  FbtnRefresh.Parent := Self;
  FbtnRefresh.Caption := T('刷新', 'Refresh');
  FbtnRefresh.Left := 222;
  FbtnRefresh.Top := 30;
  FbtnRefresh.Width := 60;
  FbtnRefresh.OnClick := BtnRefreshClick;

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Caption := T('连接方式', 'Connection');
  lbl.Left := 300;
  lbl.Top := 14;

  FcbConn := TComboBox.Create(Self);
  FcbConn.Parent := Self;
  FcbConn.Left := 300;
  FcbConn.Top := 32;
  FcbConn.Width := 130;
  FcbConn.Style := csDropDownList;
  FcbConn.Items.Add('USB (WinUSB)');
  FcbConn.Items.Add(T('串口 (COM)', 'Serial (COM)'));
  FcbConn.ItemIndex := 0;
  FcbConn.OnChange := ConnChange;

  gb := TGroupBox.Create(Self);
  gb.Parent := Self;
  gb.Caption := T('截取屏幕', 'Capture');
  gb.Left := 12;
  gb.Top := 68;
  gb.Width := 430;
  gb.Height := 150;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('截屏方式', 'Capture mode');
  lbl.Left := 16;
  lbl.Top := 24;

  FcbMode := TComboBox.Create(Self);
  FcbMode.Parent := gb;
  FcbMode.Left := 82;
  FcbMode.Top := 20;
  FcbMode.Width := 220;
  FcbMode.Style := csDropDownList;
  FcbMode.Items.Add(T('按上次保存截屏', 'Last capture'));
  FcbMode.Items.Add(T('按 240×240 截屏（鼠标选位置）', '240×240 (pick position)'));
  FcbMode.Items.Add(T('按窗口截屏（鼠标选窗口）', 'Window (pick window)'));
  FcbMode.Items.Add(T('按屏幕截屏（鼠标选显示器）', 'Screen (pick monitor)'));
  FcbMode.ItemIndex := 0;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('分辨率', 'Resolution');
  lbl.Left := 16;
  lbl.Top := 58;

  FcbRes := TComboBox.Create(Self);
  FcbRes.Parent := gb;
  FcbRes.Left := 78;
  FcbRes.Top := 54;
  FcbRes.Width := 64;
  FcbRes.Style := csDropDownList;
  FcbRes.Items.Add('60');
  FcbRes.Items.Add('120');
  FcbRes.Items.Add('240');
  FcbRes.ItemIndex := 1;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('JPEG 质量', 'JPEG quality');
  lbl.Left := 190;
  lbl.Top := 58;

  FedQuality := TEdit.Create(Self);
  FedQuality.Parent := gb;
  FedQuality.Left := 270;
  FedQuality.Top := 54;
  FedQuality.Width := 40;
  FedQuality.Text := '70';

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := '%';
  lbl.Left := 314;
  lbl.Top := 58;

  FbtnStream := TButton.Create(Self);
  FbtnStream.Parent := gb;
  FbtnStream.Caption := T('开始截屏', 'Start capture');
  FbtnStream.Left := 16;
  FbtnStream.Top := 96;
  FbtnStream.Width := 100;
  FbtnStream.OnClick := BtnStreamClick;

  FlblStatus := TLabel.Create(Self);
  FlblStatus.Parent := gb;
  FlblStatus.Caption := T('未开始', 'Not started');
  FlblStatus.Left := 130;
  FlblStatus.Top := 102;

  FchkHide := TCheckBox.Create(Self);
  FchkHide.Parent := gb;
  FchkHide.Caption := T('开始截屏后最小化到托盘', 'Minimize to tray after start');
  FchkHide.Left := 270;
  FchkHide.Top := 96;
  FchkHide.Width := 155;
  FchkHide.Checked := True;

  FchkStretch := TCheckBox.Create(Self);
  FchkStretch.Parent := gb;
  FchkStretch.Caption := T('允许拉伸变形（填满 240×240，不保持比例）', 'Allow stretch (fill 240×240)');
  FchkStretch.Left := 16;
  FchkStretch.Top := 122;
  FchkStretch.Width := 300;
  FchkStretch.Checked := False;
  FchkStretch.OnClick := StretchChange;

  gb := TGroupBox.Create(Self);
  gb.Parent := Self;
  gb.Caption := T('版本', 'Version');
  gb.Left := 12;
  gb.Top := 228;
  gb.Width := 430;
  gb.Height := 70;

  FlblVersion := TLabel.Create(Self);
  FlblVersion.Parent := gb;
  FlblVersion.Caption := T('当前版本 v', 'Version v') + APP_VERSION;
  FlblVersion.Left := 16;
  FlblVersion.Top := 30;

  FbtnUpdate := TButton.Create(Self);
  FbtnUpdate.Parent := gb;
  FbtnUpdate.Caption := T('检测版本升级', 'Check for updates');
  FbtnUpdate.Left := 270;
  FbtnUpdate.Top := 22;
  FbtnUpdate.Width := 140;
  FbtnUpdate.OnClick := BtnUpdateClick;

  gb := TGroupBox.Create(Self);
  gb.Parent := Self;
  gb.Caption := T('WiFi（通过 USB 下发，设备保存后自动连接）', 'WiFi (send over USB, device saves and connects)');
  gb.Left := 12;
  gb.Top := 306;
  gb.Width := 430;
  gb.Height := 70;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := 'SSID';
  lbl.Left := 12;
  lbl.Top := 26;

  FcbWifiSsid := TComboBox.Create(Self);
  FcbWifiSsid.Parent := gb;
  FcbWifiSsid.Left := 50;
  FcbWifiSsid.Top := 22;
  FcbWifiSsid.Width := 120;

  FbtnWifiScan := TButton.Create(Self);
  FbtnWifiScan.Parent := gb;
  FbtnWifiScan.Caption := T('扫描', 'Scan');
  FbtnWifiScan.Left := 176;
  FbtnWifiScan.Top := 20;
  FbtnWifiScan.Width := 48;
  FbtnWifiScan.OnClick := BtnWifiScanClick;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('密码', 'Password');
  lbl.Left := 230;
  lbl.Top := 26;

  FEdWifiPass := TEdit.Create(Self);
  FEdWifiPass.Parent := gb;
  FEdWifiPass.Left := 280;
  FEdWifiPass.Top := 22;
  FEdWifiPass.Width := 84;
  FEdWifiPass.PasswordChar := '*';

  FbtnWifi := TButton.Create(Self);
  FbtnWifi.Parent := gb;
  FbtnWifi.Caption := T('发送', 'Send');
  FbtnWifi.Left := 372;
  FbtnWifi.Top := 20;
  FbtnWifi.Width := 48;
  FbtnWifi.OnClick := BtnWifiClick;

  FStatusBar := TStatusBar.Create(Self);
  FStatusBar.Parent := Self;
  FStatusBar.SimpleText := T('就绪', 'Ready');

  SetDoubleBufferedRec(Self);

  ConnChange(nil);

  ClientWidth := 456;
  ClientHeight := 400;
end;

procedure TFormMain.SetDoubleBufferedRec(Ctrl: TWinControl);
var
  i: Integer;
begin
  Ctrl.DoubleBuffered := True;
  for i := 0 to Ctrl.ControlCount - 1 do
    if Ctrl.Controls[i] is TWinControl then
      SetDoubleBufferedRec(TWinControl(Ctrl.Controls[i]));
end;

procedure TFormMain.InitTray;
var
  mi: TMenuItem;
begin
  FPM := TPopupMenu.Create(Self);

  mi := TMenuItem.Create(FPM);
  mi.Caption := T('显示主窗口', 'Show main window');
  mi.OnClick := MenuShowClick;
  FPM.Items.Add(mi);

  mi := TMenuItem.Create(FPM);
  mi.Caption := '-';
  FPM.Items.Add(mi);

  mi := TMenuItem.Create(FPM);
  mi.Caption := T('截取屏幕（开始/停止）', 'Capture (start/stop)');
  mi.OnClick := MenuToggleClick;
  FPM.Items.Add(mi);

  mi := TMenuItem.Create(FPM);
  mi.Caption := '-';
  FPM.Items.Add(mi);

  mi := TMenuItem.Create(FPM);
  mi.Caption := T('退出', 'Exit');
  mi.OnClick := MenuExitClick;
  FPM.Items.Add(mi);

  FTray := TTrayIcon.Create(Self);
  FTray.Icon.Handle := LoadIcon(0, IDI_APPLICATION);
  FTray.Hint := T(APP_TITLE, 'Fish Display');
  FTray.PopupMenu := FPM;
  FTray.OnDblClick := TrayDblClick;
  FTray.Visible := True;
end;

procedure TFormMain.RefreshPorts;
var
  reg: TRegistry;
  names: TStringList;
  i: Integer;
begin
  FcbPort.Items.Clear;
  names := TStringList.Create;
  reg := TRegistry.Create(KEY_READ);
  try
    reg.RootKey := HKEY_LOCAL_MACHINE;
    if reg.OpenKeyReadOnly('HARDWARE\DEVICEMAP\SERIALCOMM') then
    begin
      reg.GetValueNames(names);
      for i := 0 to names.Count - 1 do
        FcbPort.Items.Add(reg.ReadString(names[i]));
      reg.CloseKey;
    end;
  finally
    reg.Free;
    names.Free;
  end;
  if FcbPort.Items.Count > 0 then
    FcbPort.ItemIndex := 0;
end;

procedure TFormMain.ShowMain;
begin
  if WindowState = wsMinimized then
    WindowState := wsNormal;
  Show;
  Application.BringToFront;
  SetForegroundWindow(Handle);
end;

function TFormMain.ValidateStart: Boolean;
var
  res, q: Integer;
  useWinUsb: Boolean;
begin
  Result := False;
  if FStream <> nil then
    Exit;

  useWinUsb := (FcbConn.ItemIndex <> 1);

  if (not useWinUsb) and (Trim(FcbPort.Text) = '') then
  begin
    ShowMessage(T('请先选择串口（点“刷新”）', 'Select a serial port first (click Refresh)'));
    Exit;
  end;

  res := StrToIntDef(FcbRes.Text, 120);
  if (res <> 60) and (res <> 120) and (res <> 240) then
  begin
    ShowMessage(T('分辨率应为 60 / 120 / 240', 'Resolution must be 60 / 120 / 240'));
    Exit;
  end;

  q := StrToIntDef(Trim(FedQuality.Text), 70);
  if (q < 10) or (q > 100) then
  begin
    ShowMessage(T('JPEG 质量应在 10~100', 'JPEG quality must be 10-100'));
    Exit;
  end;

  Result := True;
end;

procedure TFormMain.CreateStream;
var
  port: string;
  res, q: Integer;
  useWinUsb: Boolean;
begin
  useWinUsb := (FcbConn.ItemIndex <> 1);
  port := Trim(FcbPort.Text);
  res := StrToIntDef(FcbRes.Text, 120);
  q := StrToIntDef(Trim(FedQuality.Text), 70);

  FStream := TStreamThread.Create(port, res, q, useWinUsb);
  FbtnStream.Caption := T('停止截屏', 'Stop capture');
  FStatusBar.SimpleText := T('开始截屏', 'Capturing');
end;

procedure TFormMain.StartPick(AKind: Integer);
begin
  FPickKind := AKind;
  FPicking := True;
  FPickButtonWasDown := False;
  FPickTarget := 0;
  FFrame.Visible := True;
  FFrame.BringToFront;
  Screen.Cursor := crCross;
  FPickTimer.Enabled := True;

  case AKind of
    CAPMODE_REGION:
      begin
        FFrame.SetFixedSize;
        FStatusBar.SimpleText := T('移动鼠标，让红框右下角对准目标，点击左键确认', 'Move the mouse: frame bottom-right on target, left-click to confirm');
      end;
    CAPMODE_WINDOW:
      begin
        FStatusBar.SimpleText := T('鼠标移到目标窗口上（红框会框住它），点击左键确认', 'Move over the target window (frame highlights it), left-click to confirm');
      end;
    CAPMODE_SCREEN:
      begin
        FStatusBar.SimpleText := Format(T('检测到 %d 个屏幕，鼠标移到目标屏幕点击左键确认', 'Detected %d monitor(s); move to the target monitor, left-click to confirm'),
          [Screen.MonitorCount]);
      end;
  end;

  if FchkHide.Checked then
    Hide;
end;

procedure TFormMain.StartStream;
var
  h: HWND;
begin
  if not ValidateStart then
    Exit;

  case FcbMode.ItemIndex of
    CAPMODE_LAST:
      begin
        if FHasLast then
        begin
          { 不再显示选取框，直接用上次的模式和区域 }
          GCaptureHwnd := 0;
          if (FLastMode = CAPMODE_WINDOW) and (FLastClass <> '') and
            (FLastTitle <> '') then
          begin
            h := FindWindow(PChar(FLastClass), PChar(FLastTitle));
            if (h <> 0) and IsWindowVisible(h) then
              GCaptureHwnd := h;   // 上次那个窗口还在 → 继续跟随它
          end;
          GCaptureRect := FLastRect;
          CreateStream;
          if FchkHide.Checked then
            Hide;
        end
        else if GHasCapturePos then
        begin
          GCaptureHwnd := 0;
          GCaptureRect := Rect(GCaptureX, GCaptureY,
            GCaptureX + CAPTURE_SIZE, GCaptureY + CAPTURE_SIZE);
          CreateStream;
          if FchkHide.Checked then
            Hide;
        end
        else
          StartPick(CAPMODE_REGION);   // 还没保存过 → 先让鼠标选一次
      end;
    CAPMODE_REGION:
      StartPick(CAPMODE_REGION);
    CAPMODE_WINDOW:
      StartPick(CAPMODE_WINDOW);
    CAPMODE_SCREEN:
      StartPick(CAPMODE_SCREEN);
  else
    begin
      CreateStream;
      if FchkHide.Checked then
        Hide;
    end;
  end;
end;

function IsOurWindow(h: HWND): Boolean;
var
  pid: DWORD;
begin
  Result := False;
  if h = 0 then
    Exit;
  pid := 0;
  GetWindowThreadProcessId(h, pid);
  Result := (pid = GetCurrentProcessId);
end;

function MonitorRect(hMon: HMONITOR; out R: TRect): Boolean;
var
  mi: TMonitorInfo;
begin
  mi.cbSize := SizeOf(TMonitorInfo);
  Result := GetMonitorInfo(hMon, @mi);
  if Result then
    R := mi.rcMonitor;
end;

procedure TFormMain.PickTimer(Sender: TObject);
var
  pt: TPoint;
  h: HWND;
  r: TRect;
begin
  if (not FPicking) or (FFrame = nil) then
    Exit;

  GetCursorPos(pt);

  case FPickKind of
    CAPMODE_REGION:
      begin
        { 让鼠标正处于红框的右下角 }
        FFrame.Left := pt.X - FFrame.Width;
        FFrame.Top := pt.Y - FFrame.Height;
      end;

    CAPMODE_WINDOW:
      begin
        h := WindowFromPoint(pt);
        if h <> 0 then
          h := GetAncestor(h, GA_ROOT);
        if (h <> 0) and (h <> GetDesktopWindow) and (not IsOurWindow(h)) then
        begin
          if GetWindowRect(h, r) then
          begin
            FPickTarget := h;
            FFrame.SetCaptureBounds(r);
          end;
        end;
      end;

    CAPMODE_SCREEN:
      begin
        h := MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if (h <> 0) and (MonitorRect(h, r)) then
          FFrame.SetCaptureBounds(r);
      end;
  end;

  { 按一下再松开 = 确定 }
  if FPickButtonWasDown then
  begin
    if GetAsyncKeyState(VK_LBUTTON) >= 0 then
    begin
      FPickButtonWasDown := False;
      FinishPick;
    end;
  end
  else if GetAsyncKeyState(VK_LBUTTON) < 0 then
    FPickButtonWasDown := True;
end;

procedure TFormMain.EscTimer(Sender: TObject);
begin
  if GetAsyncKeyState(VK_ESCAPE) < 0 then
  begin
    if FEscWasDown then
      Exit;
    FEscWasDown := True;

    if FPicking then
    begin
      // 正在鼠标选位置/窗口/屏幕 → 取消
      CancelPick;
      ShowMain;
    end
    else if FStream <> nil then
    begin
      // 正在截屏 → 停止
      StopStream;
      ShowMain;
    end;
  end
  else
    FEscWasDown := False;
end;

procedure TFormMain.FinishPick;
var
  buf: array[0..255] of Char;
  cls, title: string;
  cr: TRect;
begin
  FPicking := False;
  FPickTimer.Enabled := False;
  Screen.Cursor := crDefault;

  case FPickKind of
    CAPMODE_REGION:
      begin
        GCaptureHwnd := 0;
        GCaptureX := FFrame.CaptureRect.Left;
        GCaptureY := FFrame.CaptureRect.Top;
        GCaptureRect := Rect(GCaptureX, GCaptureY,
          GCaptureX + CAPTURE_SIZE, GCaptureY + CAPTURE_SIZE);
        GHasCapturePos := True;
        SaveCapturePos;
        SaveLastState(CAPMODE_REGION, GCaptureRect, '', '');
      end;
    CAPMODE_WINDOW:
      begin
        GCaptureHwnd := FPickTarget;
        GCaptureRect := FFrame.CaptureRect;   // 先填窗口矩形；之后按客户区实时取
        cls := '';
        title := '';
        if (FPickTarget <> 0) and IsWindow(FPickTarget) then
        begin
          GetClassName(FPickTarget, buf, SizeOf(buf) div SizeOf(buf[0]));
          cls := buf;
          GetWindowText(FPickTarget, buf, SizeOf(buf) div SizeOf(buf[0]));
          title := buf;
          if Winapi.Windows.GetClientRect(FPickTarget, cr) and
            (cr.Right > 0) and (cr.Bottom > 0) then
          begin
            MapWindowPoints(FPickTarget, 0, cr, 2);
            GCaptureRect := cr;   // 保存客户区（"按上次保存"用）
          end;
        end;
        SaveLastState(CAPMODE_WINDOW, GCaptureRect, cls, title);
      end;
    CAPMODE_SCREEN:
      begin
        GCaptureHwnd := 0;
        GCaptureRect := FFrame.CaptureRect;
        SaveLastState(CAPMODE_SCREEN, GCaptureRect, '', '');
      end;
  end;

  if FFrame <> nil then
    FFrame.Visible := False;   // 红框消失
  FPickKind := 0;

  CreateStream;
  if FchkHide.Checked then
    Hide;
end;

procedure TFormMain.CancelPick;
begin
  FPicking := False;
  FPickKind := 0;
  FPickTimer.Enabled := False;
  Screen.Cursor := crDefault;
  if FFrame <> nil then
    FFrame.Visible := False;
end;

function IniPath: string;
begin
  // 存在程序旁边，和注册表双写；注册表写不进去时也能记住
  Result := ExtractFilePath(ParamStr(0)) + 'FishPC.ini';
end;

procedure TFormMain.SaveCapturePos;
var
  reg: TRegistry;
  ini: TIniFile;
begin
  reg := TRegistry.Create(KEY_WRITE);
  try
    reg.RootKey := HKEY_CURRENT_USER;
    if reg.OpenKey('Software\Fish\FishPC', True) then
    begin
      reg.WriteInteger('CaptureX', GCaptureX);
      reg.WriteInteger('CaptureY', GCaptureY);
      reg.CloseKey;
    end;
  finally
    reg.Free;
  end;

  try
    ini := TIniFile.Create(IniPath);
    try
      ini.WriteString('Capture', 'X', IntToStr(GCaptureX));
      ini.WriteString('Capture', 'Y', IntToStr(GCaptureY));
    finally
      ini.Free;
    end;
  except
  end;
end;

procedure TFormMain.SaveLastState(AMode: Integer; const R: TRect;
  const AClass, ATitle: string);
var
  reg: TRegistry;
  ini: TIniFile;
begin
  FLastMode := AMode;
  FLastRect := R;
  FLastClass := AClass;
  FLastTitle := ATitle;
  FHasLast := True;

  reg := TRegistry.Create(KEY_WRITE);
  try
    reg.RootKey := HKEY_CURRENT_USER;
    if reg.OpenKey('Software\Fish\FishPC', True) then
    begin
      reg.WriteInteger('LastMode', AMode);
      reg.WriteInteger('LastLeft', R.Left);
      reg.WriteInteger('LastTop', R.Top);
      reg.WriteInteger('LastRight', R.Right);
      reg.WriteInteger('LastBottom', R.Bottom);
      reg.WriteString('LastClass', AClass);
      reg.WriteString('LastTitle', ATitle);
      reg.CloseKey;
    end;
  finally
    reg.Free;
  end;

  try
    ini := TIniFile.Create(IniPath);
    try
      ini.WriteInteger('Capture', 'LastMode', AMode);
      ini.WriteInteger('Capture', 'LastLeft', R.Left);
      ini.WriteInteger('Capture', 'LastTop', R.Top);
      ini.WriteInteger('Capture', 'LastRight', R.Right);
      ini.WriteInteger('Capture', 'LastBottom', R.Bottom);
      ini.WriteString('Capture', 'LastClass', AClass);
      ini.WriteString('Capture', 'LastTitle', ATitle);
    finally
      ini.Free;
    end;
  except
  end;
end;

procedure TFormMain.LoadCapturePos;
var
  reg: TRegistry;
  ini: TIniFile;
  x, y: Integer;
  s: string;

  procedure ApplyPos(AX, AY: Integer);
  begin
    GCaptureX := AX;
    GCaptureY := AY;
    GCaptureRect := Rect(AX, AY, AX + CAPTURE_SIZE, AY + CAPTURE_SIZE);
    GHasCapturePos := True;
    if FFrame <> nil then
    begin
      FFrame.SetFixedSize;
      FFrame.Left := AX - CAPTURE_BORDER;
      FFrame.Top := AY - CAPTURE_BORDER;
    end;
  end;

begin
  { 先读程序旁边的 FishPC.ini }
  if FileExists(IniPath) then
  begin
    try
      ini := TIniFile.Create(IniPath);
      try
        s := ini.ReadString('Capture', 'X', '');
        if s <> '' then
          ApplyPos(StrToIntDef(s, 0),
            StrToIntDef(ini.ReadString('Capture', 'Y', '0'), 0));

        s := ini.ReadString('Capture', 'LastMode', '');
        if s <> '' then
        begin
          FLastMode := StrToIntDef(s, 0);
          FLastRect.Left := ini.ReadInteger('Capture', 'LastLeft', 0);
          FLastRect.Top := ini.ReadInteger('Capture', 'LastTop', 0);
          FLastRect.Right := ini.ReadInteger('Capture', 'LastRight', 0);
          FLastRect.Bottom := ini.ReadInteger('Capture', 'LastBottom', 0);
          FLastClass := ini.ReadString('Capture', 'LastClass', '');
          FLastTitle := ini.ReadString('Capture', 'LastTitle', '');
          FHasLast := (FLastRect.Right > FLastRect.Left) and
            (FLastRect.Bottom > FLastRect.Top);
        end;
      finally
        ini.Free;
      end;
    except
    end;
  end;

  { 还没读到 → 从注册表读（旧位置） }
  if (not GHasCapturePos) and (not FHasLast) then
  begin
    try
      reg := TRegistry.Create(KEY_READ);
      try
        reg.RootKey := HKEY_CURRENT_USER;
        if reg.OpenKeyReadOnly('Software\Fish\FishPC') then
        begin
          if reg.ValueExists('CaptureX') and reg.ValueExists('CaptureY') then
          begin
            x := reg.ReadInteger('CaptureX');
            y := reg.ReadInteger('CaptureY');
            ApplyPos(x, y);
          end;

          if reg.ValueExists('LastMode') then
          begin
            FLastMode := reg.ReadInteger('LastMode');
            FLastRect.Left := reg.ReadInteger('LastLeft');
            FLastRect.Top := reg.ReadInteger('LastTop');
            FLastRect.Right := reg.ReadInteger('LastRight');
            FLastRect.Bottom := reg.ReadInteger('LastBottom');
            FLastClass := reg.ReadString('LastClass');
            FLastTitle := reg.ReadString('LastTitle');
            FHasLast := (FLastRect.Right > FLastRect.Left) and
              (FLastRect.Bottom > FLastRect.Top);
          end;

          reg.CloseKey;
        end;
      finally
        reg.Free;
      end;
    except
    end;
  end;
end;

procedure TFormMain.LoadLanguage;
var
  ini: TIniFile;
  s: string;
begin
  // FishPC.ini 的 [UI] Lan=cn / en；改完要重启程序
  if not FileExists(IniPath) then
    Exit;
  try
    ini := TIniFile.Create(IniPath);
    try
      s := Trim(ini.ReadString('UI', 'Lan', ''));
      if s <> '' then
        GLang := LowerCase(s);
    finally
      ini.Free;
    end;
  except
  end;
end;

procedure TFormMain.SaveSettings;
var
  ini: TIniFile;
begin
  try
    ini := TIniFile.Create(IniPath);
    try
      ini.WriteInteger('UI', 'Mode', FcbMode.ItemIndex);
      ini.WriteInteger('UI', 'Res', FcbRes.ItemIndex);
      ini.WriteInteger('UI', 'Quality', StrToIntDef(Trim(FedQuality.Text), 70));
      ini.WriteInteger('UI', 'Stretch', Ord(FchkStretch.Checked));
      ini.WriteString('UI', 'Lan', GLang);
    finally
      ini.Free;
    end;
  except
  end;
end;

procedure TFormMain.LoadSettings;
var
  ini: TIniFile;
  v: Integer;
begin
  if not FileExists(IniPath) then
    Exit;
  try
    ini := TIniFile.Create(IniPath);
    try
      v := ini.ReadInteger('UI', 'Mode', -1);
      if (v >= 0) and (v <= FcbMode.Items.Count - 1) then
        FcbMode.ItemIndex := v;

      v := ini.ReadInteger('UI', 'Res', -1);
      if (v >= 0) and (v <= FcbRes.Items.Count - 1) then
        FcbRes.ItemIndex := v;

      v := ini.ReadInteger('UI', 'Quality', -1);
      if (v >= 10) and (v <= 100) then
        FedQuality.Text := IntToStr(v);

      v := ini.ReadInteger('UI', 'Stretch', -1);
      if v >= 0 then
      begin
        FchkStretch.Checked := v <> 0;
        GStretchImage := FchkStretch.Checked;
      end;
    finally
      ini.Free;
    end;
  except
  end;
end;

procedure TFormMain.ConnChange(Sender: TObject);
begin
  FcbPort.Enabled := (FcbConn.ItemIndex = 1);
  FbtnRefresh.Enabled := (FcbConn.ItemIndex = 1);
end;

procedure TFormMain.StretchChange(Sender: TObject);
begin
  GStretchImage := FchkStretch.Checked;
end;

procedure TFormMain.FormMouseWheel(Sender: TObject; Shift: TShiftState;
  WheelDelta: Integer; MousePos: TPoint; var Handled: Boolean);
var
  q: Integer;
begin
  { 鼠标停在「JPEG 质量」输入框上时，滚轮调整质量（每格 5%） }
  if PtInRect(FedQuality.ClientRect, FedQuality.ScreenToClient(MousePos)) then
  begin
    q := StrToIntDef(Trim(FedQuality.Text), 70);
    if WheelDelta > 0 then
      Inc(q, 5)
    else
      Dec(q, 5);
    if q < 10 then
      q := 10;
    if q > 100 then
      q := 100;
    FedQuality.Text := IntToStr(q);
    Handled := True;
  end;
end;

procedure TFormMain.StopStream;
begin
  if FStream <> nil then
  begin
    FStream.Terminate;
    FStream.WaitFor;
    FreeAndNil(FStream);
  end;
  FbtnStream.Caption := T('开始截屏', 'Start capture');
  if (FFrame <> nil) and (not FPicking) then
    FFrame.Visible := False;
end;

procedure TFormMain.FormCloseQuery(Sender: TObject; var CanClose: Boolean);
begin
  if not FExiting then
  begin
    CanClose := False;
    Hide;
  end;
end;

procedure TFormMain.FormResize(Sender: TObject);
begin
  if WindowState = wsMinimized then
    Hide;
end;

procedure TFormMain.FormDestroy(Sender: TObject);
begin
  SaveSettings;
  if FStream <> nil then
  begin
    FStream.Terminate;
    FStream.WaitFor;
    FreeAndNil(FStream);
  end;
end;

procedure TFormMain.TimerTimer(Sender: TObject);
var
  err: string;
begin
  if FStream = nil then
    Exit;

  err := FStream.TakeError;
  if err <> '' then
  begin
    FlblStatus.Caption := T('错误: ', 'Error: ') + err;
    FStatusBar.SimpleText := T('错误: ', 'Error: ') + err;
    FreeAndNil(FStream);
    FbtnStream.Caption := T('开始截屏', 'Start capture');
    Exit;
  end;

  if FStream.Finished then
  begin
    FlblStatus.Caption := T('已停止', 'Stopped');
    FbtnStream.Caption := T('开始截屏', 'Start capture');
    FreeAndNil(FStream);
    Exit;
  end;

  FlblStatus.Caption := Format(T('发送中 %.1f fps  (%d B/帧)', 'Sending %.1f fps  (%d B/frame)'),
    [FStream.FPS, FStream.LastSize]);
end;

procedure TFormMain.BtnRefreshClick(Sender: TObject);
begin
  RefreshPorts;
end;

procedure TFormMain.BtnStreamClick(Sender: TObject);
begin
  if FStream <> nil then
    StopStream
  else
    StartStream;
end;

procedure TFormMain.MenuShowClick(Sender: TObject);
begin
  ShowMain;
end;

procedure TFormMain.MenuToggleClick(Sender: TObject);
begin
  if FStream <> nil then
    StopStream
  else
    StartStream;
end;

procedure TFormMain.MenuExitClick(Sender: TObject);
begin
  FExiting := True;
  Close;
end;

procedure TFormMain.TrayDblClick(Sender: TObject);
begin
  ShowMain;
end;

procedure TFormMain.BtnUpdateClick(Sender: TObject);
var
  json, latest, url, notes, msg: string;
begin
  if UPDATE_URL = '' then
  begin
    ShowMessage(T('当前版本 v', 'Version v') + APP_VERSION + #13#10#13#10 +
      T('未配置更新地址（UPDATE_URL 为空）', 'UPDATE_URL is not configured'));
    Exit;
  end;

  if not HttpGetText(UPDATE_URL, json) then
  begin
    ShowMessage(T('检查失败：无法连接更新地址', 'Check failed: cannot reach the update URL'));
    Exit;
  end;

  latest := JsonStringValue(json, 'version');
  url := JsonStringValue(json, 'url');
  notes := JsonStringValue(json, 'notes');

  if (latest <> '') and (VersionCmp(latest, APP_VERSION) > 0) then
  begin
    msg := T('发现新版本 v', 'New version v') + latest + T('（当前 v', ' (current v') + APP_VERSION + T('）', ')');
    if notes <> '' then
      msg := msg + #13#10#13#10 + notes;
    if url <> '' then
      msg := msg + #13#10#13#10 + T('下载地址：', 'Download: ') + #13#10 + url;
    ShowMessage(msg);
  end
  else
    ShowMessage(T('当前已是最新版本 v', 'Already up to date, v') + APP_VERSION);
end;

function RawContains(const S, Sub: RawByteString): Boolean;
var
  i, j: Integer;
begin
  Result := False;
  if Sub = '' then
    Exit(True);
  for i := 1 to Length(S) - Length(Sub) + 1 do
  begin
    j := 1;
    while (j <= Length(Sub)) and (S[i + j - 1] = Sub[j]) do
      Inc(j);
    if j > Length(Sub) then
      Exit(True);
  end;
end;

{ 设备回传的 SSID 是原始字节（多为 UTF-8，老路由可能是 GBK）：
  先按 UTF-8 严格解码，不行再按系统代码页（GBK）解码 }
function DecodeSsidText(const Raw: RawByteString): string;
var
  n: Integer;
begin
  Result := '';
  if Raw = '' then
    Exit;
  n := MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, PAnsiChar(Raw),
    Length(Raw), nil, 0);
  if n > 0 then
  begin
    SetLength(Result, n);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, PAnsiChar(Raw),
      Length(Raw), PWideChar(Result), n);
  end
  else
  begin
    n := MultiByteToWideChar(CP_ACP, 0, PAnsiChar(Raw), Length(Raw), nil, 0);
    SetLength(Result, n);
    if n > 0 then
      MultiByteToWideChar(CP_ACP, 0, PAnsiChar(Raw), Length(Raw),
        PWideChar(Result), n);
  end;
end;

function BuildCfgPayload(const SSID: RawByteString; const Pass: string): RawByteString;
var
  p: RawByteString;
begin
  p := 'SSID=';
  p := p + SSID;
  p := p + AnsiChar(10);
  p := p + 'PASS=';
  p := p + AnsiString(Pass);
  Result := p;
end;

function TFormMain.SendCfgAndRead(const Payload: RawByteString; WaitResponse: Boolean;
  out Resp: RawByteString): Boolean;
var
  b: RawByteString;
  h: array[0..17] of Byte;
  pkt: TMemoryStream;
  i: Integer;
  v: Cardinal;
  port: string;
  usb: TWinUsbDevice;
  sp: TSerialPort;
  bb: Byte;
  started: Cardinal;

  procedure AppendByte(C: Byte);
  begin
    Resp := Resp + AnsiChar(C);
  end;

begin
  Result := False;
  Resp := '';
  b := Payload;

  FillChar(h, SizeOf(h), 0);
  h[0] := Ord('F');
  h[1] := Ord('I');
  h[2] := Ord('S');
  h[3] := Ord('H');
  h[4] := 1;    // version
  h[5] := 3;    // type = 配置帧
  v := Cardinal(Length(b));
  for i := 0 to 3 do
    h[14 + i] := Byte((v shr (i * 8)) and $FF);

  pkt := TMemoryStream.Create;
  try
    pkt.WriteBuffer(h, SizeOf(h));
    if Length(b) > 0 then
      pkt.WriteBuffer(b[1], Length(b));
    pkt.Position := 0;

    if FcbConn.ItemIndex <> 1 then
    begin
      usb := TWinUsbDevice.Create;
      try
        if not usb.Open(FISH_WINUSB_INTERFACE_GUID) then
        begin
          ShowMessage(T('打开 WinUSB 设备失败: ', 'Failed to open WinUSB device: ') +
            usb.LastError);
          Exit;
        end;
        Result := usb.Write(pkt.Memory^, pkt.Size);
        if Result then
        begin
          if WaitResponse then
          begin
            started := GetTickCount;
            while (GetTickCount - started) < 20000 do
            begin
              if usb.ReadByte(bb, 100) then
              begin
                AppendByte(bb);
                if RawContains(Resp, '#END') then
                  Break;
              end;
            end;
            { 把 #END 之后的 '\n' 和设备 ACK(0xA5) 读掉，
              否则残留字节会让下一次响应错位（第一行变成 ??FISHAP） }
            if RawContains(Resp, '#END') then
            begin
              started := GetTickCount;
              while (GetTickCount - started) < 1000 do
              begin
                if usb.ReadByte(bb, 100) then
                  if bb = $A5 then
                    Break;
              end;
            end;
          end
          else
            usb.ReadAck(500);
        end;
      finally
        usb.Free;
      end;
    end
    else
    begin
      port := Trim(FcbPort.Text);
      if port = '' then
      begin
        ShowMessage(T('请先选择串口', 'Select a serial port first'));
        Exit;
      end;
      sp := TSerialPort.Create;
      try
        if not sp.Open(port) then
        begin
          ShowMessage(T('打开串口失败: ', 'Failed to open serial port: ') + port);
          Exit;
        end;
        Result := sp.Write(pkt.Memory^, pkt.Size);
        if Result then
        begin
          if WaitResponse then
          begin
            started := GetTickCount;
            while (GetTickCount - started) < 20000 do
            begin
              if sp.ReadByte(bb, 100) then
              begin
                AppendByte(bb);
                if RawContains(Resp, '#END') then
                  Break;
              end;
            end;
            if RawContains(Resp, '#END') then
            begin
              started := GetTickCount;
              while (GetTickCount - started) < 1000 do
              begin
                if sp.ReadByte(bb, 100) then
                  if bb = $A5 then
                    Break;
              end;
            end;
          end
          else
            sp.ReadAck(500);
        end;
      finally
        sp.Free;
      end;
    end;
  finally
    pkt.Free;
  end;
end;

procedure TFormMain.BtnWifiClick(Sender: TObject);
var
  resp: RawByteString;
  ok: Boolean;
  payload: RawByteString;
begin
  if FStream <> nil then
  begin
    ShowMessage(T('请先停止截屏再发送 WiFi 配置', 'Stop streaming before sending WiFi config'));
    Exit;
  end;
  if Trim(FcbWifiSsid.Text) = '' then
  begin
    ShowMessage(T('请先点“扫描”选择 WiFi', 'Click Scan and pick a WiFi first'));
    Exit;
  end;

  // 从下拉框选的：把设备回传的 SSID 原始字节原样发回去（不走编码转换）；
  // 手动输入的：发文本
  if (FcbWifiSsid.ItemIndex >= 0) and
     (FcbWifiSsid.ItemIndex < Length(FWifiRaw)) then
    payload := BuildCfgPayload(FWifiRaw[FcbWifiSsid.ItemIndex],
      Trim(FEdWifiPass.Text))
  else
    payload := BuildCfgPayload(AnsiString(Trim(FcbWifiSsid.Text)),
      Trim(FEdWifiPass.Text));

  ok := SendCfgAndRead(payload, False, resp);
  if ok then
    ShowMessage(T('WiFi 配置已发送（设备会保存并连接）',
      'WiFi config sent (device will save and connect)'))
  else
    ShowMessage(T('发送失败', 'Send failed'));
end;

procedure TFormMain.BtnWifiScanClick(Sender: TObject);
var
  resp: RawByteString;
  ok: Boolean;
  errText: string;
  startPos, i, n: Integer;

  procedure HandleLine(const rawLine0: RawByteString);
  var
    rawLine, rawSsid: RawByteString;
    decLine: string;
    j, pipePos: Integer;
    rssiText: string;
  begin
    rawLine := rawLine0;
    if (Length(rawLine) > 0) and (rawLine[Length(rawLine)] = #13) then
      rawLine := Copy(rawLine, 1, Length(rawLine) - 1);

    decLine := Trim(DecodeSsidText(rawLine));
    if (decLine = '') or (decLine = '#END') or (Pos('FISHAP', decLine) > 0) then
      Exit;
    if Copy(decLine, 1, 4) = 'ERR=' then
    begin
      errText := decLine;
      Exit;
    end;

    // 最后一个 '|' 前面是 SSID
    pipePos := 0;
    j := Length(rawLine);
    while j >= 1 do
    begin
      if rawLine[j] = '|' then
      begin
        pipePos := j;
        Break;
      end;
      Dec(j);
    end;

    if pipePos > 0 then
    begin
      rawSsid := Copy(rawLine, 1, pipePos - 1);
      rssiText := ' (' + Trim(DecodeSsidText(Copy(rawLine, pipePos + 1,
        Length(rawLine) - pipePos))) + ')';
    end
    else
    begin
      rawSsid := rawLine;
      rssiText := '';
    end;

    FcbWifiSsid.Items.Add(Trim(DecodeSsidText(rawSsid)) + rssiText);
    SetLength(FWifiRaw, Length(FWifiRaw) + 1);
    FWifiRaw[High(FWifiRaw)] := rawSsid;
  end;

begin
  errText := '';
  if FStream <> nil then
  begin
    ShowMessage(T('请先停止截屏再扫描 WiFi', 'Stop streaming before scanning WiFi'));
    Exit;
  end;

  Screen.Cursor := crHourGlass;
  try
    ok := SendCfgAndRead('SCAN', True, resp);
  finally
    Screen.Cursor := crDefault;
  end;

  if not ok then
  begin
    ShowMessage(T('扫描失败', 'Scan failed'));
    Exit;
  end;

  // 把原始响应存一份，方便排查
  if Length(resp) > 0 then
  begin
    try
      with TFileStream.Create(ExtractFilePath(ParamStr(0)) + 'lastscan.bin',
        fmCreate) do
      try
        WriteBuffer(resp[1], Length(resp));
      finally
        Free;
      end;
    except
    end;
  end;

  FcbWifiSsid.Items.Clear;
  SetLength(FWifiRaw, 0);

  n := Length(resp);
  startPos := 1;
  i := 1;
  while i <= n do
  begin
    if resp[i] = #10 then
    begin
      HandleLine(Copy(resp, startPos, i - startPos));
      startPos := i + 1;
    end;
    Inc(i);
  end;
  if startPos <= n then
    HandleLine(Copy(resp, startPos, n - startPos + 1));

  if FcbWifiSsid.Items.Count = 0 then
  begin
    if errText <> '' then
      ShowMessage(T('设备扫描失败: ', 'Device scan failed: ') + errText)
    else
      ShowMessage(T('没有扫描到 WiFi', 'No WiFi networks found'));
  end
  else
    FcbWifiSsid.ItemIndex := 0;
end;

end.
