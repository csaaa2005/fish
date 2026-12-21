unit FishPCMain;

interface

uses
  Winapi.Windows, Winapi.Messages, Winapi.WinInet, Winapi.MultiMon, Winapi.ShellAPI,
  System.SysUtils, System.Types, System.Classes, System.StrUtils, System.Win.Registry,
  System.IniFiles,
  Vcl.Graphics, Vcl.Controls, Vcl.Forms, Vcl.Dialogs, Vcl.StdCtrls,
  Vcl.ExtCtrls, Vcl.ComCtrls, Vcl.Menus,
  FishStream, FishFrame, FishCapture, FishLang, FishSerial, FishWinUsb, FishWlan, FishPaint, FishAsr, FishVideo;

const
  APP_TITLE = 'Fish 副屏';
  APP_VERSION = '0.1.0';
  // 版本检查地址：返回 JSON，例如
  //   {"version": "0.2.0", "url": "https://.../download", "notes": "更新说明"}
  // 留空则点击“检测版本升级”只提示当前版本
  UPDATE_URL = 'https://geektone.net/fish/version.json';

  // 截屏方式
  CAPMODE_LAST   = 0;   // 按上次保存的位置（240×240）
  CAPMODE_REGION = 1;   // 按 240×240，鼠标点位置
  CAPMODE_WINDOW = 2;   // 按窗口，鼠标选窗口
  CAPMODE_SCREEN = 3;   // 按屏幕，鼠标选显示器

type
  TFormMain = class(TForm)
  private
    FStream: TStreamThread;
    FVideoStream: TStreamThread;
    FbtnVideoPlay: TButton;
    FbtnVideoSave: TButton;
    FcbVideoFit: TComboBox;
    FVideoInfo: TLabel;
    FProgVideo: TProgressBar;
    FLastVideoDir: string;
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
    FcbFishSpecies: TComboBox;
    FcbFishSize: TComboBox;
    FcbFishColor: TComboBox;
    FbtnFishAdd: TButton;
    FcbFishSpeed: TComboBox;
    FbtnFishSpeed: TButton;
    FLstFish: TListBox;
    FcbFishRegion: TComboBox;
    FbtnFishRegion: TButton;
    FbtnFishFeed: TButton;
    FbtnFishPaint: TButton;
    FbtnFishEdit: TButton;
    FcbFishForm: TComboBox;
    FbtnFishForm: TButton;
    FchkMic: TCheckBox;
    FEdMicTh: TEdit;
    FbtnMic: TButton;
    FbtnAsr: TButton;
    FbtnFishList: TButton;
    FbtnFishDel: TButton;
    FFishSlots: array of Integer;
    FFishSpeciesList: array of Integer;
    FFishColorList: array of Integer;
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
    procedure BtnFishAddClick(Sender: TObject);
    procedure BtnFishSpeedClick(Sender: TObject);
    procedure BtnFishListClick(Sender: TObject);
    procedure BtnFishDelClick(Sender: TObject);
    procedure RefreshFishList;
    procedure BtnFishRegionClick(Sender: TObject);
    procedure BtnFishFeedClick(Sender: TObject);
    procedure BtnFishPaintClick(Sender: TObject);
    procedure BtnFishEditClick(Sender: TObject);
    procedure BtnFishFormClick(Sender: TObject);
    procedure BtnMicClick(Sender: TObject);
    procedure BtnAsrClick(Sender: TObject);
    procedure BtnRefreshClick(Sender: TObject);
    procedure BtnStreamClick(Sender: TObject);
    procedure BtnVideoPlayClick(Sender: TObject);
    procedure BtnVideoSaveClick(Sender: TObject);
    procedure BtnUpdateClick(Sender: TObject);
    procedure BtnWifiClick(Sender: TObject);
    procedure BtnWifiScanClick(Sender: TObject);
    function SendCfgAndRead(const Payload: RawByteString; WaitResponse: Boolean;
      out Resp: RawByteString; FrameType: Byte = 3; AckTimeout: Integer = 500): Boolean;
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
  FcbConn.Items.Add(T('WiFi (TCP)', 'WiFi (TCP)'));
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

  gb := TGroupBox.Create(Self);
  gb.Parent := Self;
  gb.Caption := T('鱼缸（通过 USB 放鱼，设备保存）', 'Fish tank (add via USB, saved on device)');
  gb.Left := 12;
  gb.Top := 382;
  gb.Width := 430;
  gb.Height := 282;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('种类', 'Species');
  lbl.Left := 12;
  lbl.Top := 26;

  FcbFishSpecies := TComboBox.Create(Self);
  FcbFishSpecies.Parent := gb;
  FcbFishSpecies.Left := 54;
  FcbFishSpecies.Top := 22;
  FcbFishSpecies.Width := 120;
  FcbFishSpecies.Style := csDropDownList;
  FcbFishSpecies.Items.Add('布尔灯鱼');
  FcbFishSpecies.Items.Add('堆栈水母');
  FcbFishSpecies.Items.Add('黄金溢出指针');
  FcbFishSpecies.Items.Add('碎片小虾');
  FcbFishSpecies.Items.Add('灯笼死锁鱼');
  FcbFishSpecies.Items.Add('利维坦GC巨鲸');
  FcbFishSpecies.Items.Add('像素河豚');
  FcbFishSpecies.Items.Add('寄存器寄居蟹');
  FcbFishSpecies.Items.Add('频闪蝴蝶鱼');
  FcbFishSpecies.Items.Add('几何折纸鳐');
  FcbFishSpecies.Items.Add('薛定谔猫鱼');
  FcbFishSpecies.Items.Add('边界回声鱼');
  FcbFishSpecies.Items.Add('游标鹦嘴鱼');
  FcbFishSpecies.Items.Add('链路海鳝');
  FcbFishSpecies.Items.Add('位面刺尾鱼');
  FcbFishSpecies.Items.Add('矢量翻车鱼');
  FcbFishSpecies.Items.Add('键帽虾虎鱼');
  FcbFishSpecies.Items.Add('指令飞鱼');
  FcbFishSpecies.Items.Add('断层斧腹鱼');
  FcbFishSpecies.Items.Add('镜栅玻璃鱿');
  FcbFishSpecies.Items.Add('热端甲鲶');
  FcbFishSpecies.Items.Add('冒号海马');
  FcbFishSpecies.Items.Add('中断狮子鱼');
  FcbFishSpecies.Items.Add('收发长吻鱼');
  FcbFishSpecies.Items.Add('空格比目鱼');
  FcbFishSpecies.Items.Add('校验箱鲀');
  FcbFishSpecies.Items.Add('反相刀鱼');
  FcbFishSpecies.Items.Add('时钟皇带鱼');
  FcbFishSpecies.ItemIndex := 0;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('大小', 'Size');
  lbl.Left := 182;
  lbl.Top := 26;

  FcbFishSize := TComboBox.Create(Self);
  FcbFishSize.Parent := gb;
  FcbFishSize.Left := 220;
  FcbFishSize.Top := 22;
  FcbFishSize.Width := 62;
  FcbFishSize.Style := csDropDownList;
  FcbFishSize.Items.Add(T('幼体', 'Baby'));
  FcbFishSize.Items.Add(T('小', 'Small'));
  FcbFishSize.Items.Add(T('中', 'Medium'));
  FcbFishSize.Items.Add(T('大', 'Large'));
  FcbFishSize.Items.Add(T('成体', 'Adult'));
  FcbFishSize.ItemIndex := 2;

  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('颜色', 'Color');
  lbl.Left := 290;
  lbl.Top := 26;

  FcbFishColor := TComboBox.Create(Self);
  FcbFishColor.Parent := gb;
  FcbFishColor.Left := 330;
  FcbFishColor.Top := 22;
  FcbFishColor.Width := 56;
  FcbFishColor.Style := csDropDownList;
  FcbFishColor.Items.Add(T('原色', 'Original'));
  FcbFishColor.Items.Add(T('暖色', 'Warm'));
  FcbFishColor.Items.Add(T('冷色', 'Cool'));
  FcbFishColor.ItemIndex := 0;

  FbtnFishAdd := TButton.Create(Self);
  FbtnFishAdd.Parent := gb;
  FbtnFishAdd.Caption := T('放鱼', 'Add');
  FbtnFishAdd.Left := 394;
  FbtnFishAdd.Top := 20;
  FbtnFishAdd.Width := 34;
  FbtnFishAdd.OnClick := BtnFishAddClick;
  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('速度', 'Speed');
  lbl.Left := 12;
  lbl.Top := 66;

  FcbFishSpeed := TComboBox.Create(Self);
  FcbFishSpeed.Parent := gb;
  FcbFishSpeed.Left := 54;
  FcbFishSpeed.Top := 62;
  FcbFishSpeed.Width := 100;
  FcbFishSpeed.Style := csDropDownList;
  FcbFishSpeed.Items.Add(T('很慢', 'Very slow'));
  FcbFishSpeed.Items.Add(T('慢', 'Slow'));
  FcbFishSpeed.Items.Add(T('中', 'Normal'));
  FcbFishSpeed.Items.Add(T('快', 'Fast'));
  FcbFishSpeed.Items.Add(T('很快', 'Very fast'));
  FcbFishSpeed.ItemIndex := 2;

  FbtnFishSpeed := TButton.Create(Self);
  FbtnFishSpeed.Parent := gb;
  FbtnFishSpeed.Caption := T('应用', 'Apply');
  FbtnFishSpeed.Left := 162;
  FbtnFishSpeed.Top := 60;
  FbtnFishSpeed.Width := 60;
  FbtnFishSpeed.OnClick := BtnFishSpeedClick;
  FbtnFishEdit := TButton.Create(Self);
  FbtnFishEdit.Parent := gb;
  FbtnFishEdit.Caption := T('编辑', 'Edit');
  FbtnFishEdit.Left := 322;
  FbtnFishEdit.Top := 186;
  FbtnFishEdit.Width := 60;
  FbtnFishEdit.OnClick := BtnFishEditClick;
  FbtnFishPaint := TButton.Create(Self);
  FbtnFishPaint.Parent := gb;
  FbtnFishPaint.Caption := T('手绘鱼', 'Paint');
  FbtnFishPaint.Left := 322;
  FbtnFishPaint.Top := 250;
  FbtnFishPaint.Width := 60;
  FbtnFishPaint.OnClick := BtnFishPaintClick;
  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('形态', 'Form');
  lbl.Left := 12;
  lbl.Top := 96;

  FcbFishForm := TComboBox.Create(Self);
  FcbFishForm.Parent := gb;
  FcbFishForm.Left := 54;
  FcbFishForm.Top := 92;
  FcbFishForm.Width := 80;
  FcbFishForm.Style := csDropDownList;
  FcbFishForm.Items.Add(T('字符', 'Characters'));
  FcbFishForm.Items.Add(T('轮廓', 'Outline'));
  FcbFishForm.Items.Add(T('像素', 'Pixels'));
  FcbFishForm.ItemIndex := 2;

  FbtnFishForm := TButton.Create(Self);
  FbtnFishForm.Parent := gb;
  FbtnFishForm.Caption := T('应用', 'Apply');
  FbtnFishForm.Left := 142;
  FbtnFishForm.Top := 90;
  FbtnFishForm.Width := 50;
  FbtnFishForm.OnClick := BtnFishFormClick;
  FchkMic := TCheckBox.Create(Self);
  FchkMic.Parent := gb;
  FchkMic.Left := 210;
  FchkMic.Top := 94;
  FchkMic.Width := 60;
  FchkMic.Caption := T('声控', 'Mic');
  FchkMic.Checked := True;

  FEdMicTh := TEdit.Create(Self);
  FEdMicTh.Parent := gb;
  FEdMicTh.Left := 270;
  FEdMicTh.Top := 92;
  FEdMicTh.Width := 44;
  FEdMicTh.Text := '900';

  FbtnMic := TButton.Create(Self);
  FbtnMic.Parent := gb;
  FbtnMic.Caption := T('应用', 'Apply');
  FbtnMic.Left := 318;
  FbtnMic.Top := 90;
  FbtnMic.Width := 50;
  FbtnMic.OnClick := BtnMicClick;
  FbtnAsr := TButton.Create(Self);
  FbtnAsr.Parent := gb;
  FbtnAsr.Caption := T('联网…', 'ASR…');
  FbtnAsr.Left := 374;
  FbtnAsr.Top := 90;
  FbtnAsr.Width := 50;
  FbtnAsr.OnClick := BtnAsrClick;
  FLstFish := TListBox.Create(Self);
  FLstFish.Parent := gb;
  FLstFish.Left := 12;
  FLstFish.Top := 122;
  FLstFish.Width := 300;
  FLstFish.Height := 92;

  FbtnFishList := TButton.Create(Self);
  FbtnFishList.Parent := gb;
  FbtnFishList.Caption := T('刷新', 'Refresh');
  FbtnFishList.Left := 322;
  FbtnFishList.Top := 122;
  FbtnFishList.Width := 60;
  FbtnFishList.OnClick := BtnFishListClick;

  FbtnFishDel := TButton.Create(Self);
  FbtnFishDel.Parent := gb;
  FbtnFishDel.Caption := T('删除', 'Delete');
  FbtnFishDel.Left := 322;
  FbtnFishDel.Top := 154;
  FbtnFishDel.Width := 60;
  FbtnFishDel.OnClick := BtnFishDelClick;
  lbl := TLabel.Create(Self);
  lbl.Parent := gb;
  lbl.Caption := T('区域', 'Region');
  lbl.Left := 236;
  lbl.Top := 66;

  FcbFishRegion := TComboBox.Create(Self);
  FcbFishRegion.Parent := gb;
  FcbFishRegion.Left := 274;
  FcbFishRegion.Top := 62;
  FcbFishRegion.Width := 70;
  FcbFishRegion.Style := csDropDownList;
  FcbFishRegion.Items.Add(T('青蓝', 'Blue'));
  FcbFishRegion.Items.Add(T('紫', 'Purple'));
  FcbFishRegion.Items.Add(T('珊瑚', 'Coral'));
  FcbFishRegion.Items.Add(T('白光', 'White'));
  FcbFishRegion.ItemIndex := 0;

  FbtnFishRegion := TButton.Create(Self);
  FbtnFishRegion.Parent := gb;
  FbtnFishRegion.Caption := T('应用', 'Apply');
  FbtnFishRegion.Left := 350;
  FbtnFishRegion.Top := 60;
  FbtnFishRegion.Width := 60;
  FbtnFishRegion.OnClick := BtnFishRegionClick;

  FbtnFishFeed := TButton.Create(Self);
  FbtnFishFeed.Parent := gb;
  FbtnFishFeed.Caption := T('喂食', 'Feed');
  FbtnFishFeed.Left := 322;
  FbtnFishFeed.Top := 218;
  FbtnFishFeed.Width := 60;
  FbtnFishFeed.OnClick := BtnFishFeedClick;
  gb := TGroupBox.Create(Self);
  gb.Parent := Self;
  gb.Caption := T('视频（240×240，≤30 秒，无声音）', 'Video (240x240, <=30s, no sound)');
  gb.Left := 12;
  gb.Top := 670;
  gb.Width := 430;
  gb.Height := 108;

  FbtnVideoPlay := TButton.Create(Self);
  FbtnVideoPlay.Parent := gb;
  FbtnVideoPlay.Caption := T('播放视频文件', 'Play video file');
  FbtnVideoPlay.Left := 16;
  FbtnVideoPlay.Top := 20;
  FbtnVideoPlay.Width := 110;
  FbtnVideoPlay.OnClick := BtnVideoPlayClick;

  FbtnVideoSave := TButton.Create(Self);
  FbtnVideoSave.Parent := gb;
  FbtnVideoSave.Caption := T('保存视频到设备', 'Save video to device');
  FbtnVideoSave.Left := 136;
  FbtnVideoSave.Top := 20;
  FbtnVideoSave.Width := 120;
  FbtnVideoSave.OnClick := BtnVideoSaveClick;

  FcbVideoFit := TComboBox.Create(Self);
  FcbVideoFit.Parent := gb;
  FcbVideoFit.Left := 262;
  FcbVideoFit.Top := 20;
  FcbVideoFit.Width := 156;
  FcbVideoFit.Style := csDropDownList;
  FcbVideoFit.Items.Add(T('等比例缩小（留黑边）', 'Fit (letterbox)'));
  FcbVideoFit.Items.Add(T('截取最大方形（居中）', 'Crop max square'));
  FcbVideoFit.ItemIndex := 0;

  FVideoInfo := TLabel.Create(Self);
  FVideoInfo.Parent := gb;
  FVideoInfo.Left := 16;
  FVideoInfo.Top := 52;
  FVideoInfo.Width := 400;
  FVideoInfo.Height := 24;
  FVideoInfo.AutoSize := False;
  FVideoInfo.Caption := 'UP/DN 键切换：养鱼 / 播放视频 / 截屏';

  FProgVideo := TProgressBar.Create(Self);
  FProgVideo.Parent := gb;
  FProgVideo.Left := 16;
  FProgVideo.Top := 80;
  FProgVideo.Width := 398;
  FProgVideo.Height := 16;
  FProgVideo.Min := 0;
  FProgVideo.Max := 100;
  FProgVideo.Position := 0;
  FProgVideo.Visible := False;

  FStatusBar := TStatusBar.Create(Self);
  FStatusBar.Parent := Self;
  FStatusBar.SimpleText := T('就绪', 'Ready');

  SetDoubleBufferedRec(Self);

  ConnChange(nil);

  ClientWidth := 456;
  ClientHeight := 790;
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

  useWinUsb := (FcbConn.ItemIndex = 0);

  if (FcbConn.ItemIndex = 1) and (Trim(FcbPort.Text) = '') then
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
  useWinUsb := (FcbConn.ItemIndex = 0);
  port := Trim(FcbPort.Text);
  res := StrToIntDef(FcbRes.Text, 120);
  q := StrToIntDef(Trim(FedQuality.Text), 70);

  FStream := TStreamThread.Create(port, res, q, useWinUsb, FcbConn.ItemIndex = 2);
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
      ini.WriteString('Video', 'LastDir', FLastVideoDir);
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

      FLastVideoDir := ini.ReadString('Video', 'LastDir', '');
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
  if FVideoStream <> nil then
  begin
    FVideoStream.Terminate;
    FVideoStream.WaitFor;
    FreeAndNil(FVideoStream);
  end;
  if FStream <> nil then
  begin
    FStream.Terminate;
    FStream.WaitFor;
    FreeAndNil(FStream);
  end;
end;

procedure TFormMain.BtnVideoPlayClick(Sender: TObject);
var
  dlg: TOpenDialog;
  tmpDir, src: string;
  frames: Integer;
  afps: Double;
  fitMode: string;
begin
  if FVideoStream <> nil then
  begin
    FVideoStream.Terminate;
    FVideoStream.WaitFor;
    FreeAndNil(FVideoStream);
    FbtnVideoPlay.Caption := T('播放视频文件', 'Play video file');
    FStatusBar.SimpleText := T('视频播放已停止', 'Video stopped');
    Exit;
  end;
  if FStream <> nil then
  begin
    ShowMessage(T('请先停止截屏', 'Stop capture first'));
    Exit;
  end;
  dlg := TOpenDialog.Create(Self);
  try
    dlg.Title := T('选择要推流播放的视频', 'Choose video');
    dlg.Filter := '视频 (*.mp4;*.avi;*.mov;*.mkv;*.wmv;*.flv)|*.mp4;*.avi;*.mov;*.mkv;*.wmv;*.flv|所有文件|*.*';
    if FLastVideoDir <> '' then
      dlg.InitialDir := FLastVideoDir;
    if not dlg.Execute then
      Exit;
    src := dlg.FileName;
    FLastVideoDir := ExtractFilePath(src);
    SaveSettings;
  finally
    dlg.Free;
  end;
  tmpDir := ExtractFilePath(ParamStr(0)) + 'fishvid_frames';
  if FcbVideoFit.ItemIndex = 1 then
    fitMode := 'crop'
  else
    fitMode := 'fit';
  Screen.Cursor := crHourGlass;
  try
    if not VideoExtract(src, tmpDir, 12, 70, 0, frames, afps, fitMode) then
    begin
      ShowMessage(T('视频解码失败（需要 Python + OpenCV）', 'Video decode failed') + #13#10 + FishVideoLog);
      Exit;
    end;
  finally
    Screen.Cursor := crDefault;
  end;
  FVideoStream := TStreamThread.Create(Trim(FcbPort.Text), 240, 80,
    FcbConn.ItemIndex = 0, FcbConn.ItemIndex = 2, True);
  FVideoStream.SetVideo(tmpDir, Round(afps));
  FVideoStream.Start;
  FbtnVideoPlay.Caption := T('停止视频', 'Stop video');
  FVideoInfo.Caption := Format(T('推流中：%d 帧，%.1f fps（设备切到截屏模式）',
    'Streaming %d frames, %.1f fps'), [frames, afps]);
  FStatusBar.SimpleText := T('视频推流中', 'Video streaming');
end;

procedure TFormMain.BtnVideoSaveClick(Sender: TObject);
const
  CHUNK = 32768;
var
  dlg: TOpenDialog;
  tmpDir, src, fvid: string;
  frames, total, fpsOut, off, len: Integer;
  afps: Double;
  data, r, payload: RawByteString;
  fs: TFileStream;
  fitMode: string;
begin
  { 发送前先停掉正在进行的截屏 / 视频推流，并把设备切回养鱼模式（停止本地视频解码）：
    把 CPU 全让给传输 }
  if FVideoStream <> nil then
  begin
    FVideoStream.Terminate;
    FVideoStream.WaitFor;
    FreeAndNil(FVideoStream);
    FbtnVideoPlay.Caption := T('播放视频文件', 'Play video file');
  end;
  if FStream <> nil then
    StopStream;
  SendCfgAndRead('UIMODE 0', True, r);
  dlg := TOpenDialog.Create(Self);
  try
    dlg.Title := T('选择要保存到设备的视频（≤30 秒）', 'Choose video (<=30s)');
    dlg.Filter := '视频 (*.mp4;*.avi;*.mov;*.mkv;*.wmv;*.flv)|*.mp4;*.avi;*.mov;*.mkv;*.wmv;*.flv|所有文件|*.*';
    if FLastVideoDir <> '' then
      dlg.InitialDir := FLastVideoDir;
    if not dlg.Execute then
      Exit;
    src := dlg.FileName;
    FLastVideoDir := ExtractFilePath(src);
    SaveSettings;
  finally
    dlg.Free;
  end;
  tmpDir := ExtractFilePath(ParamStr(0)) + 'fishvid_save_frames';
  if FcbVideoFit.ItemIndex = 1 then
    fitMode := 'crop'
  else
    fitMode := 'fit';
  Screen.Cursor := crHourGlass;
  try
    if not VideoExtract(src, tmpDir, 12, 70, 30, frames, afps, fitMode) then
    begin
      ShowMessage(T('视频解码失败（需要 Python + OpenCV）', 'Video decode failed') + #13#10 + FishVideoLog);
      Exit;
    end;
    fpsOut := Round(afps);
    if fpsOut < 1 then
      fpsOut := 12;
    fvid := ExtractFilePath(ParamStr(0)) + 'fishvid.fvid';
    if not VideoPack(tmpDir, fvid, fpsOut, frames, total) then
    begin
      ShowMessage(T('视频打包/大小校验失败', 'Video pack/size check failed') + #13#10 + FishVideoLog);
      Exit;
    end;
    if (total <= 0) or (total > $BD8000) then
    begin
      ShowMessage(T('视频文件太大：', 'Video too large: ') + IntToStr(total));
      Exit;
    end;
    fs := TFileStream.Create(fvid, fmOpenRead);
    try
      SetLength(data, fs.Size);
      fs.ReadBuffer(data[1], fs.Size);
    finally
      fs.Free;
    end;
  finally
    Screen.Cursor := crDefault;
  end;
  Screen.Cursor := crHourGlass;
  FProgVideo.Max := total;
  FProgVideo.Position := 0;
  FProgVideo.Visible := True;
  FbtnVideoSave.Enabled := False;
  try
    off := 0;
    while off < total do
    begin
      len := total - off;
      if len > CHUNK then
        len := CHUNK;
      SetLength(payload, 8 + len);
      Move(off, payload[1], 4);
      Move(total, payload[5], 4);
      Move(data[off + 1], payload[9], len);
      { 第一片设备要擦除整个范围（几 MB，可能好几秒）才回 ACK → ACK 等待放宽到 15 秒。
        否则 ACK 还没到就发下一片，残留的 0xA5 会污染后面的 VIDQ 响应（"VID" 变 "ID"）。 }
      if not SendCfgAndRead(payload, False, r, 6, 15000) then
      begin
        ShowMessage(T('视频传输失败', 'Video transfer failed'));
        Exit;
      end;
      off := off + len;
      FProgVideo.Position := off;
      FStatusBar.SimpleText := Format(T('保存视频 %d%%', 'Saving %d%%'), [off * 100 div total]);
      Application.ProcessMessages;
    end;
    FProgVideo.Position := FProgVideo.Max;
    Application.ProcessMessages;
  finally
    FbtnVideoSave.Enabled := True;
    Screen.Cursor := crDefault;
  end;
  FProgVideo.Visible := False;
  if SendCfgAndRead('VIDQ', True, r) then
  begin
    if Pos(RawByteString('VID ' + IntToStr(frames) + ' ' + IntToStr(fpsOut) + ' '), r) > 0 then
      ShowMessage(Format(T('视频已存入设备：%d 帧，%d fps，%d 字节', 'Saved: %d frames, %d fps, %d bytes'),
        [frames, fpsOut, total]))
    else
      ShowMessage(T('设备校验失败：', 'Device verify failed: ') + string(r));
  end
  else
    ShowMessage(T('查询设备视频信息失败', 'VIDQ failed'));
  FVideoInfo.Caption := Format(T('设备视频：%d 帧 %d fps %d 字节', '%d frames %d fps %d bytes'),
    [frames, fpsOut, total]);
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

procedure TFormMain.RefreshFishList;
var
  resp: RawByteString;
  lines: TStringList;
  i, j, slot, sp, sz, co: Integer;
  s, name, sizeName, colorName: string;

  function ReadIntAt(const S: string; var Pos: Integer): Integer;
  var
    e: Integer;
  begin
    while (Pos <= Length(S)) and (S[Pos] = ' ') do
      Inc(Pos);
    e := Pos;
    while (e <= Length(S)) and (S[e] <> ' ') do
      Inc(e);
    Result := StrToIntDef(Copy(S, Pos, e - Pos), -1);
    Pos := e;
  end;

begin
  FLstFish.Items.Clear;
  SetLength(FFishSlots, 0);
  SetLength(FFishSpeciesList, 0);
  SetLength(FFishColorList, 0);
  if not SendCfgAndRead('FISHLIST', True, resp) then
    Exit;
  lines := TStringList.Create;
  try
    lines.Text := string(AnsiString(resp));
    for i := 0 to lines.Count - 1 do
    begin
      s := Trim(lines[i]);
      if (s = '') or (s = 'FISHL') or (s = '#END') then
        Continue;
      j := 1;
      slot := ReadIntAt(s, j);
      sp := ReadIntAt(s, j);
      sz := ReadIntAt(s, j);
      co := ReadIntAt(s, j);
      if (slot < 0) or (sp < 0) or ((sp > 27) and (sp <> 255)) then
        Continue;
      name := '';
      if sp = 255 then
        name := T('手绘鱼', 'Painted fish')
      else if sp < FcbFishSpecies.Items.Count then
        name := FcbFishSpecies.Items[sp];
      sizeName := '';
      if (sz >= 0) and (sz < FcbFishSize.Items.Count) then
        sizeName := FcbFishSize.Items[sz];
      colorName := '';
      if (co >= 0) and (co < FcbFishColor.Items.Count) then
        colorName := FcbFishColor.Items[co];
      if sp = 255 then
        colorName := Format('sprite %d', [co]);
      FLstFish.Items.Add(Format('#%d  %s  %s  %s', [slot, name, sizeName, colorName]));
      SetLength(FFishSlots, Length(FFishSlots) + 1);
      FFishSlots[High(FFishSlots)] := slot;
      SetLength(FFishSpeciesList, Length(FFishSpeciesList) + 1);
      FFishSpeciesList[High(FFishSpeciesList)] := sp;
      SetLength(FFishColorList, Length(FFishColorList) + 1);
      FFishColorList[High(FFishColorList)] := co;
    end;
  finally
    lines.Free;
  end;
end;

procedure TFormMain.BtnFishFeedClick(Sender: TObject);
var
  resp: RawByteString;
begin
  if SendCfgAndRead('FEED 0', True, resp) then
  begin
    if Pos('FEEDOK', string(resp)) > 0 then
      FStatusBar.SimpleText := T('已投食', 'Food dropped')
    else
      FStatusBar.SimpleText := T('投食失败', 'Feed failed');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;

procedure TFormMain.BtnFishRegionClick(Sender: TObject);
var
  rg: Integer;
  resp: RawByteString;
begin
  rg := FcbFishRegion.ItemIndex;
  if rg < 0 then
    rg := 0;
  if SendCfgAndRead(AnsiString(Format('REGION %d', [rg])), True, resp) then
  begin
    if Pos('REGIONOK', string(resp)) > 0 then
      FStatusBar.SimpleText := T('区域已设置：', 'Region set: ') + FcbFishRegion.Items[rg]
    else
      FStatusBar.SimpleText := T('设置区域失败', 'Set region failed');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;
procedure TFormMain.BtnAsrClick(Sender: TObject);
var
  resp: RawByteString;
  raw, cfg, s: string;
  f: TFishAsrForm;
  payload: RawByteString;
  e, sp, musSens, voiceSens: Integer;
begin
  cfg := '';
  if SendCfgAndRead('ASRGET', True, resp) then
  begin
    raw := UTF8ToString(resp);
    if Copy(raw, 1, 4) = 'ASR ' then
    begin
      e := Pos(#10, raw);
      if e > 5 then
        cfg := Trim(Copy(raw, 5, e - 5))
      else
        cfg := Trim(Copy(raw, 5, Length(raw) - 4));
    end;
  end;
  musSens := 50;
  voiceSens := 50;
  if SendCfgAndRead('SENSGET', True, resp) then
  begin
    raw := UTF8ToString(resp);
    if Copy(raw, 1, 5) = 'SENS ' then
    begin
      e := Pos(#10, raw);
      if e > 6 then
        s := Trim(Copy(raw, 6, e - 6))
      else
        s := Trim(Copy(raw, 6, Length(raw) - 5));
      sp := Pos(' ', s);
      if sp > 0 then
      begin
        musSens := StrToIntDef(Copy(s, 1, sp - 1), 50);
        voiceSens := StrToIntDef(Copy(s, sp + 1, Length(s) - sp), 50);
      end;
    end;
  end;
  f := TFishAsrForm.Create(Self);
  try
    if cfg <> '' then
      f.LoadFromConfig(cfg);
    f.LoadSens(musSens, voiceSens);
    if f.ShowModal = mrOk then
    begin
      payload := 'ASRCFG ';
      payload := payload + RawByteString(UTF8Encode(f.CfgString));
      if SendCfgAndRead(payload, True, resp) and (Pos('ASRCFGOK', string(resp)) > 0) then
      begin
        SendCfgAndRead('ASREN ' + IntToStr(Ord(f.Enabled)), True, resp);
        SendCfgAndRead('MUSSENS ' + IntToStr(f.MusSens), True, resp);
        SendCfgAndRead('ASRSENS ' + IntToStr(f.VoiceSens), True, resp);
        FStatusBar.SimpleText := T('语音识别/灵敏度配置已发送', 'ASR/sensitivity config sent');
      end
      else
        FStatusBar.SimpleText := T('语音识别配置发送失败', 'ASR config failed');
    end;
  finally
    f.Free;
  end;
end;
procedure TFormMain.BtnMicClick(Sender: TObject);
var
  resp: RawByteString;
begin
  if SendCfgAndRead(AnsiString('MIC ' + IntToStr(Ord(FchkMic.Checked))), True, resp) then
  begin
    if Pos('MICOK', string(resp)) > 0 then
    begin
      if Trim(FEdMicTh.Text) <> '' then
        SendCfgAndRead(AnsiString('MICTH ' + Trim(FEdMicTh.Text)), True, resp);
      FStatusBar.SimpleText := T('声控已设置', 'Mic set');
    end
    else
      FStatusBar.SimpleText := T('设置声控失败', 'Set mic failed');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;
procedure TFormMain.BtnFishFormClick(Sender: TObject);
var
  fm: Integer;
  resp: RawByteString;
begin
  fm := FcbFishForm.ItemIndex + 1;
  if SendCfgAndRead(AnsiString(Format('FORM %d', [fm])), True, resp) then
  begin
    if Pos('FORMOK', string(resp)) > 0 then
      FStatusBar.SimpleText := T('形态已设置：', 'Form set: ') + FcbFishForm.Items[FcbFishForm.ItemIndex]
    else
      FStatusBar.SimpleText := T('设置形态失败', 'Set form failed');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;
procedure TFormMain.BtnFishEditClick(Sender: TObject);
var
  idx, slot, sp: Integer;
  resp: RawByteString;
  txt, line: string;
  p, q, i, w, h: Integer;
  hex: string;
  f: TFishPaintForm;
begin
  idx := FLstFish.ItemIndex;
  if (idx < 0) or (idx >= Length(FFishSlots)) or (idx >= Length(FFishSpeciesList)) then
  begin
    FStatusBar.SimpleText := T('请先在列表里选中一条手绘鱼', 'Select a painted fish first');
    Exit;
  end;
  sp := FFishSpeciesList[idx];
  if sp <> 255 then
  begin
    ShowMessage(T('只能编辑手绘鱼（先点“手绘鱼”新建）', 'Only painted fish can be edited'));
    Exit;
  end;
  slot := FFishSlots[idx];
  if not SendCfgAndRead(AnsiString(Format('GETSPR %d', [slot])), True, resp) then
  begin
    FStatusBar.SimpleText := T('读取像素失败', 'Failed to read sprite');
    Exit;
  end;
  txt := string(AnsiString(resp));
  if Copy(txt, 1, 3) <> 'SPR' then
  begin
    FStatusBar.SimpleText := T('读取像素失败', 'Failed to read sprite');
    Exit;
  end;
  line := Copy(txt, 1, Pos(#10, txt) - 1);
  // 解析 "SPR w h"
  p := 5;
  w := StrToIntDef(Copy(line, p, Pos(#13, line) - p), 0);
  // 简单起见：按空格解析
  w := 0;
  h := 0;
  i := 1;
  // 跳过 SPR
  while (i <= Length(line)) and (line[i] <> ' ') do
    Inc(i);
  while (i <= Length(line)) and (line[i] = ' ') do
    Inc(i);
  q := i;
  while (q <= Length(line)) and (line[q] <> ' ') do
    Inc(q);
  w := StrToIntDef(Copy(line, i, q - i), 0);
  i := q;
  while (i <= Length(line)) and (line[i] = ' ') do
    Inc(i);
  q := i;
  while (q <= Length(line)) and (line[q] >= '0') and (line[q] <= '9') do
    Inc(q);
  h := StrToIntDef(Copy(line, i, q - i), 0);
  // 第二行 = 十六进制像素
  p := Pos(#10, txt) + 1;
  hex := Trim(Copy(txt, p, Length(txt) - p));
  // 只取第一个换行前
  q := Pos(#10, hex);
  if q > 0 then
    hex := Copy(hex, 1, q - 1);
  hex := Trim(hex);

  f := TFishPaintForm.Create(Self);
  try
    f.SizeLevel := FcbFishSize.ItemIndex;
    if f.SizeLevel < 0 then
      f.SizeLevel := 2;
    f.Slot := FFishColorList[idx];
    f.LoadSprite(hex, w, h);
    if f.ShowModal = mrOk then
    begin
      if SendCfgAndRead(f.GetPayload, False, resp, 5) then
      begin
        FStatusBar.SimpleText := T('手绘鱼已更新', 'Painted fish updated');
        RefreshFishList;
      end
      else
        FStatusBar.SimpleText := T('发送失败', 'Send failed');
    end;
  finally
    f.Free;
  end;
end;
procedure TFormMain.BtnFishPaintClick(Sender: TObject);
var
  f: TFishPaintForm;
  sz: Integer;
  resp: RawByteString;
begin
  f := TFishPaintForm.Create(Self);
  try
    sz := FcbFishSize.ItemIndex;
    if sz < 0 then
      sz := 2;
    f.SizeLevel := sz;
    if f.ShowModal = mrOk then
    begin
      if SendCfgAndRead(f.GetPayload, False, resp, 5) then
      begin
        FStatusBar.SimpleText := T('手绘鱼已发送', 'Painted fish sent');
        RefreshFishList;
      end
      else
        FStatusBar.SimpleText := T('发送失败', 'Send failed');
    end;
  finally
    f.Free;
  end;
end;
procedure TFormMain.BtnFishListClick(Sender: TObject);
begin
  RefreshFishList;
end;

procedure TFormMain.BtnFishDelClick(Sender: TObject);
var
  idx, slot: Integer;
  resp: RawByteString;
begin
  idx := FLstFish.ItemIndex;
  if (idx < 0) or (idx >= Length(FFishSlots)) then
  begin
    FStatusBar.SimpleText := T('请先在列表里选中一条鱼', 'Select a fish in the list first');
    Exit;
  end;
  slot := FFishSlots[idx];
  if SendCfgAndRead(AnsiString(Format('FISHDEL %d', [slot])), True, resp) then
  begin
    if Pos('FISHDELOK', string(resp)) > 0 then
      FStatusBar.SimpleText := T('已删除', 'Deleted')
    else
      FStatusBar.SimpleText := T('删除失败', 'Delete failed');
    RefreshFishList;
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;
procedure TFormMain.BtnFishSpeedClick(Sender: TObject);
var
  lv: Integer;
  resp: RawByteString;
begin
  lv := FcbFishSpeed.ItemIndex;
  if lv < 0 then
    lv := 2;
  if SendCfgAndRead(AnsiString(Format('SPEED %d', [lv])), True, resp) then
  begin
    if Pos('SPEEDOK', string(resp)) > 0 then
      FStatusBar.SimpleText := T('速度已设置：', 'Speed set: ') + FcbFishSpeed.Items[lv]
    else
      FStatusBar.SimpleText := T('设置速度失败', 'Set speed failed');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
end;
procedure TFormMain.BtnFishAddClick(Sender: TObject);
var
  sp, sz, col: Integer;
  resp: RawByteString;
begin
  sp := FcbFishSpecies.ItemIndex;
  if sp < 0 then
    Exit;
  sz := FcbFishSize.ItemIndex;
  if sz < 0 then
    sz := 2;
  col := FcbFishColor.ItemIndex;
  if col < 0 then
    col := 0;
  if SendCfgAndRead(AnsiString(Format('FISH %d %d %d', [sp, sz, col])), True, resp) then
  begin
    if Pos('FISHOK', string(resp)) > 0 then
    begin
      FStatusBar.SimpleText := T('已放鱼：', 'Fish added: ') + FcbFishSpecies.Items[sp];
      RefreshFishList;
    end
    else
      FStatusBar.SimpleText := T('放鱼失败（鱼缸已满？）', 'Add fish failed (tank full?)');
  end
  else
    FStatusBar.SimpleText := T('发送失败', 'Send failed');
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

function HttpGetRaw(const URL: string; out Data: RawByteString): Boolean;
var
  hInet, hUrl: HINTERNET;
  buf: array[0..8191] of Byte;
  n: DWORD;
  s: RawByteString;
  t: DWORD;
begin
  Result := False;
  Data := '';
  hInet := InternetOpen('FishPC', INTERNET_OPEN_TYPE_PRECONFIG, nil, nil, 0);
  if hInet = nil then
    Exit;
  try
    t := 10000;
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
        Move(buf[0], s[Length(s) - Integer(n) + 1], n);
      end;
      Data := s;
      Result := True;
    finally
      InternetCloseHandle(hUrl);
    end;
  finally
    InternetCloseHandle(hInet);
  end;
end;

function GetTempDir: string;
var
  buf: array[0..MAX_PATH - 1] of Char;
begin
  Result := '';
  if GetTempPath(MAX_PATH, @buf[0]) > 0 then
    Result := IncludeTrailingPathDelimiter(string(buf));
end;

procedure DeleteDirTree(const Dir: string);
var
  rec: TSearchRec;
  d: string;
begin
  d := IncludeTrailingPathDelimiter(Dir);
  if System.SysUtils.FindFirst(d + '*.*', faAnyFile, rec) = 0 then
  begin
    repeat
      if (rec.Name <> '.') and (rec.Name <> '..') then
      begin
        if (rec.Attr and faDirectory) <> 0 then
          DeleteDirTree(d + rec.Name)
        else
          DeleteFile(d + rec.Name);
      end;
    until System.SysUtils.FindNext(rec) <> 0;
    System.SysUtils.FindClose(rec);
  end;
  RemoveDir(d);
end;

function ExtractFwVersion(const Resp: RawByteString): string;
var
  s: string;
  p, q: Integer;
begin
  Result := '';
  s := string(AnsiString(Resp));
  p := Pos('FISHVER ', s);
  if p = 0 then
    Exit;
  p := p + 8;
  q := p;
  while (q <= Length(s)) and (s[q] > ' ') do
    Inc(q);
  Result := Copy(s, p, q - p);
end;

procedure TFormMain.BtnUpdateClick(Sender: TObject);
var
  json, fwVer, fwUrl, fwNotes, appVer, appNotes, appFilesUrl, appBase: string;
  curFw: string;

  function QueryFw: string;
  var
    r: RawByteString;
  begin
    Result := '';
    if FStream <> nil then
      Exit;
    if SendCfgAndRead('VER', True, r) then
      Result := ExtractFwVersion(r);
  end;

  function DoFirmware: Boolean;
  const
    CHUNK = 65536;
  var
    bin, r, cmd: RawByteString;
    off, len: Integer;
  begin
    Result := False;
    if not HttpGetRaw(fwUrl, bin) then
    begin
      ShowMessage(T('固件下载失败', 'Firmware download failed'));
      Exit;
    end;
    if Length(bin) = 0 then
      Exit;
    cmd := 'OTA_BEGIN ' + IntToStr(Length(bin));
    if (not SendCfgAndRead(cmd, True, r)) or (Pos('OTAOK', string(r)) = 0) then
    begin
      ShowMessage(T('设备开始 OTA 失败', 'Device OTA begin failed'));
      Exit;
    end;
    off := 1;
    while off <= Length(bin) do
    begin
      len := Length(bin) - off + 1;
      if len > CHUNK then
        len := CHUNK;
      if not SendCfgAndRead(Copy(bin, off, len), False, r, 4) then
      begin
        ShowMessage(T('固件传输失败', 'Firmware transfer failed'));
        Exit;
      end;
      off := off + len;
    end;
    if (not SendCfgAndRead('OTA_END', True, r)) or (Pos('OTAOK', string(r)) = 0) then
    begin
      ShowMessage(T('设备结束 OTA 失败', 'Device OTA end failed'));
      Exit;
    end;
    Result := True;
  end;

  procedure DoAppUpdate;
  var
    listTxt: string;
    lines: TStringList;
    i, pp: Integer;
    name, url, fname, tmpDir, appDir, updater: string;
    data: RawByteString;
    fs: TFileStream;
  begin
    if not HttpGetText(appFilesUrl, listTxt) then
    begin
      ShowMessage(T('下载文件列表失败', 'Failed to fetch file list'));
      Exit;
    end;
    tmpDir := GetTempDir + 'FishPC_update';
    if DirectoryExists(tmpDir) then
      DeleteDirTree(tmpDir);
    ForceDirectories(tmpDir);
    lines := TStringList.Create;
    try
      lines.Text := listTxt;
      for i := 0 to lines.Count - 1 do
      begin
        name := Trim(lines[i]);
        if name = '' then
          Continue;
        pp := Pos('|', name);
        if pp > 0 then
        begin
          url := Copy(name, pp + 1, MaxInt);
          name := Copy(name, 1, pp - 1);
        end
        else
          url := appBase + name;
        fname := StringReplace(name, '/', '\', [rfReplaceAll]);
        ForceDirectories(ExtractFilePath(IncludeTrailingPathDelimiter(tmpDir) + fname));
        if not HttpGetRaw(url, data) then
        begin
          ShowMessage(T('下载失败: ', 'Download failed: ') + name);
          Exit;
        end;
        if Length(data) > 0 then
        begin
          fs := TFileStream.Create(IncludeTrailingPathDelimiter(tmpDir) + fname, fmCreate);
          try
            fs.WriteBuffer(data[1], Length(data));
          finally
            fs.Free;
          end;
        end;
      end;
    finally
      lines.Free;
    end;
    appDir := ExtractFilePath(ParamStr(0));
    updater := appDir + 'FishPCUpdater.exe';
    if not FileExists(updater) then
    begin
      ShowMessage(T('缺少 FishPCUpdater.exe，无法自动更新', 'FishPCUpdater.exe not found'));
      Exit;
    end;
    ShellExecute(0, 'open', PChar(updater),
      PChar('"' + tmpDir + '" "' + appDir + '" ' + IntToStr(GetCurrentProcessId)),
      nil, SW_SHOWNORMAL);
    FExiting := True;
    Close;
  end;

begin
  if UPDATE_URL = '' then
  begin
    ShowMessage(T('当前版本 v', 'Version v') + APP_VERSION + #13#10#13#10 +
      T('未配置更新地址（UPDATE_URL 为空）', 'UPDATE_URL is not configured'));
    Exit;
  end;

  if FStream <> nil then
  begin
    ShowMessage(T('请先停止截屏再检查升级', 'Stop streaming before checking updates'));
    Exit;
  end;

  if not HttpGetText(UPDATE_URL, json) then
  begin
    ShowMessage(T('检查失败：无法连接更新地址', 'Check failed: cannot reach the update URL'));
    Exit;
  end;

  fwVer := JsonStringValue(json, 'fw_version');
  fwUrl := JsonStringValue(json, 'fw_url');
  fwNotes := JsonStringValue(json, 'fw_notes');
  appVer := JsonStringValue(json, 'app_version');
  appNotes := JsonStringValue(json, 'app_notes');
  appFilesUrl := JsonStringValue(json, 'app_files');
  appBase := JsonStringValue(json, 'app_base');

  // 1) 固件升级（通过 USB 查询版本并推送；升级完设备重启）
  if (fwVer <> '') and (fwUrl <> '') then
  begin
    curFw := QueryFw;
    if curFw = '' then
    begin
      ShowMessage(T('未找到设备（USB），跳过固件升级', 'No device found (USB), firmware update skipped'));
    end
    else if VersionCmp(fwVer, curFw) > 0 then
    begin
      if MessageDlg(T('发现新固件 v', 'New firmware v') + fwVer +
        T('（当前 v', ' (current v') + curFw + T('）', ')') + #13#10#13#10 +
        fwNotes + #13#10#13#10 + T('立即升级？', 'Update now?'),
        mtConfirmation, [mbYes, mbNo], 0) = mrYes then
      begin
        if DoFirmware then
          ShowMessage(T('固件已升级，设备正在重启', 'Firmware updated, device rebooting'))
        else
          Exit;
      end;
    end;
  end;

  // 2) App 升级：下载文件列表 → 下载到临时目录 → 启动升级进程 → 本进程退出
  if (appVer <> '') and (appFilesUrl <> '') and
    (VersionCmp(appVer, APP_VERSION) > 0) then
  begin
    if MessageDlg(T('发现新版本 v', 'New version v') + appVer +
      T('（当前 v', ' (current v') + APP_VERSION + T('）', ')') + #13#10#13#10 +
      appNotes + #13#10#13#10 + T('下载并更新？', 'Download and update?'),
      mtConfirmation, [mbYes, mbNo], 0) = mrYes then
    begin
      DoAppUpdate;
      Exit;
    end;
  end
  else
  begin
    ShowMessage(T('当前已是最新版本 v', 'Already up to date, v') + APP_VERSION);
  end;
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
  out Resp: RawByteString; FrameType: Byte; AckTimeout: Integer): Boolean;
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
  bufc: array[0..511] of Byte;
  r, k: Integer;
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
  h[5] := FrameType;    // 3 = 配置帧 / 4 = OTA 固件数据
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
              r := usb.ReadChunk(bufc[0], SizeOf(bufc), 100);
              if r > 0 then
              begin
                for k := 0 to r - 1 do
                  AppendByte(bufc[k]);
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
            usb.ReadAck(AckTimeout);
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
            sp.ReadAck(AckTimeout);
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
  raw, s, s2, ip: string;
  st, reason, sp, sp2, e: Integer;
  started: Cardinal;
  saw_connecting: Boolean;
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
  if not ok then
  begin
    ShowMessage(T('发送失败', 'Send failed'));
    Exit;
  end;
  { 轮询设备 WiFi 状态（最多 15 秒），弹窗显示成功或失败 }
  started := GetTickCount;
  saw_connecting := False;
  while (GetTickCount - started) < 15000 do
  begin
    if SendCfgAndRead('WIFI', True, resp) then
    begin
      raw := UTF8ToString(resp);
      if Copy(raw, 1, 5) = 'WIFI ' then
      begin
        e := Pos(#10, raw);
        if e > 6 then
          s := Trim(Copy(raw, 6, e - 6))
        else
          s := Trim(Copy(raw, 6, Length(raw) - 5));
        st := -1;
        reason := 0;
        ip := '';
        sp := Pos(' ', s);
        if sp > 0 then
        begin
          st := StrToIntDef(Copy(s, 1, sp - 1), -1);
          s2 := Copy(s, sp + 1, Length(s) - sp);
          sp2 := Pos(' ', s2);
          if sp2 > 0 then
          begin
            reason := StrToIntDef(Copy(s2, 1, sp2 - 1), 0);
            ip := Copy(s2, sp2 + 1, Length(s2) - sp2);
          end;
        end;
        if st = 2 then
        begin
          ShowMessage(T('WiFi 连接成功', 'WiFi connected') + #13#10 + 'IP: ' + ip);
          Exit;
        end;
        if st = 1 then
          saw_connecting := True;
        if (st = 0) and saw_connecting then
        begin
          ShowMessage(T('WiFi 连接失败', 'WiFi connect failed') +
            ' (reason=' + IntToStr(reason) + ')');
          Exit;
        end;
      end;
    end;
    Sleep(700);
  end;
  ShowMessage(T('WiFi 连接失败/超时', 'WiFi connect failed/timeout'));
end;

procedure TFormMain.BtnWifiScanClick(Sender: TObject);
var
  aps: TWlanApArray;
  i: Integer;
begin
  Screen.Cursor := crHourGlass;
  try
    if not WlanEnumSsids(aps) then
    begin
      ShowMessage(T('获取 Windows WiFi 列表失败', 'Failed to get WiFi list from Windows'));
      Exit;
    end;
  finally
    Screen.Cursor := crDefault;
  end;

  FcbWifiSsid.Items.Clear;
  SetLength(FWifiRaw, 0);

  for i := 0 to High(aps) do
  begin
    FcbWifiSsid.Items.Add(Trim(DecodeSsidText(aps[i].SsidRaw)) +
      ' (' + IntToStr(aps[i].Quality) + '%)');
    SetLength(FWifiRaw, Length(FWifiRaw) + 1);
    FWifiRaw[High(FWifiRaw)] := aps[i].SsidRaw;
  end;

  if FcbWifiSsid.Items.Count = 0 then
    ShowMessage(T('没有扫描到 WiFi', 'No WiFi networks found'))
  else
    FcbWifiSsid.ItemIndex := 0;
end;

end.