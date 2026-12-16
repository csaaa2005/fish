unit FishFrame;

interface

uses
  Winapi.Windows, Winapi.Messages, System.SysUtils, System.Classes, Vcl.Graphics,
  Vcl.Controls, Vcl.Forms;

const
  { 抓取框边框粗细 }
  CAPTURE_BORDER = 6;
  { 抓取区域大小 }
  CAPTURE_SIZE   = 240;

type
  { 屏幕上的抓取框：只有一个边框（中间挖空），鼠标按住拖动，不挡视线 }
  TCaptureFrame = class(TForm)
  private
    FDragging: Boolean;
    FDragX, FDragY: Integer;
    FWinX, FWinY: Integer;
    FOnMoved: TNotifyEvent;
    procedure ApplyHollowRegion;
  protected
    procedure Paint; override;
    procedure WMMove(var Message: TWMMove); message WM_MOVE;
    procedure MouseDown(Button: TMouseButton; Shift: TShiftState;
      X, Y: Integer); override;
    procedure MouseMove(Shift: TShiftState; X, Y: Integer); override;
    procedure MouseUp(Button: TMouseButton; Shift: TShiftState;
      X, Y: Integer); override;
  public
    constructor Create(AOwner: TComponent); override;
    { 抓取区域（屏幕坐标，不含边框） }
    function CaptureRect: TRect;
    { 抓取框被移动时触发 }
    property OnMoved: TNotifyEvent read FOnMoved write FOnMoved;
  end;

implementation

constructor TCaptureFrame.Create(AOwner: TComponent);
begin
  { 这个窗体完全由代码创建，没有 .dfm 资源，必须用 CreateNew 而不是 Create，
    否则 TForm.Create 会去加载资源，抛 EResNotFound 'TCaptureFrame' }
  inherited CreateNew(AOwner, 0);

  BorderStyle := bsNone;
  FormStyle := fsStayOnTop;
  Color := clBlack;
  ClientWidth := CAPTURE_SIZE + 2 * CAPTURE_BORDER;
  ClientHeight := CAPTURE_SIZE + 2 * CAPTURE_BORDER;
  Position := poDesigned;
  ShowHint := False;
  FDragging := False;

  { 立即建窗口句柄，然后挖空中间，只留边框可点 }
  HandleNeeded;
  ApplyHollowRegion;
end;

procedure TCaptureFrame.ApplyHollowRegion;
var
  r, inner: HRGN;
begin
  r := CreateRectRgn(0, 0, ClientWidth, ClientHeight);
  inner := CreateRectRgn(CAPTURE_BORDER, CAPTURE_BORDER,
    ClientWidth - CAPTURE_BORDER, ClientHeight - CAPTURE_BORDER);
  CombineRgn(r, r, inner, RGN_DIFF);
  SetWindowRgn(Handle, r, True);
  DeleteObject(inner);
end;

function TCaptureFrame.CaptureRect: TRect;
begin
  Result.Left := Left + CAPTURE_BORDER;
  Result.Top := Top + CAPTURE_BORDER;
  Result.Right := Result.Left + CAPTURE_SIZE;
  Result.Bottom := Result.Top + CAPTURE_SIZE;
end;

procedure TCaptureFrame.Paint;
begin
  Canvas.Brush.Style := bsClear;
  Canvas.Pen.Color := clRed;
  Canvas.Pen.Width := 2;
  Canvas.Rectangle(0, 0, ClientWidth, ClientHeight);
end;

procedure TCaptureFrame.WMMove(var Message: TWMMove);
begin
  inherited;
  if Assigned(FOnMoved) then
    FOnMoved(Self);
end;

procedure TCaptureFrame.MouseDown(Button: TMouseButton; Shift: TShiftState;
  X, Y: Integer);
begin
  inherited;
  if Button = mbLeft then
  begin
    FDragging := True;
    FDragX := Mouse.CursorPos.X;
    FDragY := Mouse.CursorPos.Y;
    FWinX := Left;
    FWinY := Top;
    SetCapture(Handle);
  end;
end;

procedure TCaptureFrame.MouseMove(Shift: TShiftState; X, Y: Integer);
begin
  inherited;
  if FDragging then
  begin
    Left := FWinX + (Mouse.CursorPos.X - FDragX);
    Top := FWinY + (Mouse.CursorPos.Y - FDragY);
  end;
end;

procedure TCaptureFrame.MouseUp(Button: TMouseButton; Shift: TShiftState;
  X, Y: Integer);
begin
  inherited;
  if Button = mbLeft then
  begin
    FDragging := False;
    ReleaseCapture;
  end;
end;

end.
