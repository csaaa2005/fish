unit FishFrame;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, Vcl.Graphics, Vcl.Controls,
  Vcl.Forms;

const
  { 抓取框边框粗细 }
  CAPTURE_BORDER = 6;
  { 240×240 区域的大小 }
  CAPTURE_SIZE   = 240;

type
  { 屏幕上的抓取框/高亮框：只有一个边框（中间挖空），不挡视线、不挡点击 }
  TCaptureFrame = class(TForm)
  private
    procedure ApplyHollowRegion;
  protected
    procedure Paint; override;
  public
    constructor Create(AOwner: TComponent); override;
    { 把外框摆到 R 四周（R 本身是中间空心部分 = 被抓取的区域） }
    procedure SetCaptureBounds(const R: TRect);
    { 恢复到 240×240 区域用的固定大小 }
    procedure SetFixedSize;
    { 抓取区域（屏幕坐标，不含边框） }
    function CaptureRect: TRect;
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

  { 立即建窗口句柄，然后挖空中间，只留边框可点 }
  HandleNeeded;
  ApplyHollowRegion;
end;

procedure TCaptureFrame.ApplyHollowRegion;
var
  r, inner: HRGN;
begin
  r := CreateRectRgn(0, 0, Width, Height);
  inner := CreateRectRgn(CAPTURE_BORDER, CAPTURE_BORDER,
    Width - CAPTURE_BORDER, Height - CAPTURE_BORDER);
  CombineRgn(r, r, inner, RGN_DIFF);
  SetWindowRgn(Handle, r, True);
  DeleteObject(inner);
end;

procedure TCaptureFrame.SetFixedSize;
begin
  SetBounds(Left, Top, CAPTURE_SIZE + 2 * CAPTURE_BORDER,
    CAPTURE_SIZE + 2 * CAPTURE_BORDER);
  ApplyHollowRegion;
end;

procedure TCaptureFrame.SetCaptureBounds(const R: TRect);
begin
  SetBounds(R.Left - CAPTURE_BORDER, R.Top - CAPTURE_BORDER,
    (R.Right - R.Left) + 2 * CAPTURE_BORDER,
    (R.Bottom - R.Top) + 2 * CAPTURE_BORDER);
  ApplyHollowRegion;
end;

function TCaptureFrame.CaptureRect: TRect;
begin
  Result.Left := Left + CAPTURE_BORDER;
  Result.Top := Top + CAPTURE_BORDER;
  Result.Right := Left + Width - CAPTURE_BORDER;
  Result.Bottom := Top + Height - CAPTURE_BORDER;
end;

procedure TCaptureFrame.Paint;
begin
  Canvas.Brush.Style := bsClear;
  Canvas.Pen.Color := clRed;
  Canvas.Pen.Width := 3;
  Canvas.Rectangle(1, 1, ClientWidth - 1, ClientHeight - 1);
end;

end.
