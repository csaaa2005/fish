unit FishPaint;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, Vcl.Graphics, Vcl.Controls,
  Vcl.Forms, Vcl.Dialogs, Vcl.StdCtrls, Vcl.ExtCtrls, Vcl.Clipbrd;

const
  PAINT_W = 32;
  PAINT_H = 32;
  PAINT_CELL = 12;

type
  TFishPaintForm = class(TForm)
  private
    FPaint: TPaintBox;
    FPalette: TPaintBox;
    FBtnClear: TButton;
    FBtnOk: TButton;
    FBtnCancel: TButton;
    FEdText: TEdit;
    FChkStamp: TCheckBox;
    FChkWhite: TCheckBox;
    FBtnPaste: TButton;
    FColors: array[0..PAINT_W - 1, 0..PAINT_H - 1] of Integer;
    FPal: array[0..15] of TColor;
    FCur: Integer;
    FCurColor: Integer;
    FErase: Boolean;
    FDown: Boolean;
    FSizeLevel: Integer;
    FSlot: Integer;
    procedure DoPaint(Sender: TObject);
    procedure DoMouseDown(Sender: TObject; Button: TMouseButton;
      Shift: TShiftState; X, Y: Integer);
    procedure DoMouseMove(Sender: TObject; Shift: TShiftState; X, Y: Integer);
    procedure DoMouseUp(Sender: TObject; Button: TMouseButton;
      Shift: TShiftState; X, Y: Integer);
    procedure DoPalettePaint(Sender: TObject);
    procedure DoPaletteDown(Sender: TObject; Button: TMouseButton;
      Shift: TShiftState; X, Y: Integer);
    procedure DoClear(Sender: TObject);
    procedure DoOk(Sender: TObject);
    procedure DoCancel(Sender: TObject);
    procedure PutCell(X, Y: Integer);
    procedure StampText(const Text: string; X, Y: Integer);
    procedure DoPaste(Sender: TObject);
    function NearestPal(c: TColor): Integer;
  public
    constructor Create(AOwner: TComponent); override;
    function GetPayload: RawByteString;
    procedure LoadSprite(const Hex: string; W, H: Integer);
    property SizeLevel: Integer read FSizeLevel write FSizeLevel;
    property Slot: Integer read FSlot write FSlot;
  end;

implementation

function PaintColorTo565(c: TColor): Integer; forward;
function Color565ToTColor(v: Integer): TColor; forward;

constructor TFishPaintForm.Create(AOwner: TComponent);
var
  i, x, y: Integer;
begin
  inherited CreateNew(AOwner);
  Caption := '手绘鱼（鱼头朝右，尾巴在左）';
  BorderStyle := bsDialog;
  Position := poScreenCenter;
  ClientWidth := 640;
  ClientHeight := 420;
  FSizeLevel := 2;
  FSlot := 255;
  FCur := 2;
  FCurColor := 0;

  FPal[0] := clBlack;
  FPal[1] := clWhite;
  FPal[2] := clRed;
  FPal[3] := RGB(255, 128, 0);
  FPal[4] := clYellow;
  FPal[5] := RGB(0, 200, 0);
  FPal[6] := clAqua;
  FPal[7] := clBlue;
  FPal[8] := RGB(128, 0, 255);
  FPal[9] := clFuchsia;
  FPal[10] := RGB(160, 100, 60);
  FPal[11] := clGray;
  FPal[12] := clSilver;
  FPal[13] := RGB(0, 128, 128);
  FPal[14] := RGB(255, 180, 180);
  FPal[15] := RGB(200, 230, 160);

  FCurColor := PaintColorTo565(FPal[2]);

  for y := 0 to PAINT_H - 1 do
    for x := 0 to PAINT_W - 1 do
      FColors[x, y] := -1;

  FPaint := TPaintBox.Create(Self);
  FPaint.Parent := Self;
  FPaint.Left := 12;
  FPaint.Top := 12;
  FPaint.Width := PAINT_W * PAINT_CELL;
  FPaint.Height := PAINT_H * PAINT_CELL;
  FPaint.OnPaint := DoPaint;
  FPaint.OnMouseDown := DoMouseDown;
  FPaint.OnMouseMove := DoMouseMove;
  FPaint.OnMouseUp := DoMouseUp;

  FPalette := TPaintBox.Create(Self);
  FPalette.Parent := Self;
  FPalette.Left := 412;
  FPalette.Top := 12;
  FPalette.Width := 8 * 26;
  FPalette.Height := 2 * 26;
  FPalette.OnPaint := DoPalettePaint;
  FPalette.OnMouseDown := DoPaletteDown;

  FBtnClear := TButton.Create(Self);
  FBtnClear.Parent := Self;
  FBtnClear.Caption := '清空';
  FBtnClear.Left := 412;
  FBtnClear.Top := 76;
  FBtnClear.Width := 80;
  FBtnClear.OnClick := DoClear;

  FBtnOk := TButton.Create(Self);
  FBtnOk.Parent := Self;
  FBtnOk.Caption := '发送到设备';
  FBtnOk.Left := 412;
  FBtnOk.Top := 112;
  FBtnOk.Width := 100;
  FBtnOk.OnClick := DoOk;

  FBtnCancel := TButton.Create(Self);
  FBtnCancel.Parent := Self;
  FBtnCancel.Caption := '取消';
  FBtnCancel.Left := 412;
  FBtnCancel.Top := 148;
  FBtnCancel.Width := 80;
  FBtnCancel.OnClick := DoCancel;

  FEdText := TEdit.Create(Self);
  FEdText.Parent := Self;
  FEdText.Left := 412;
  FEdText.Top := 190;
  FEdText.Width := 150;
  FEdText.Text := '><(((º>';

  FChkStamp := TCheckBox.Create(Self);
  FChkStamp.Parent := Self;
  FChkStamp.Left := 412;
  FChkStamp.Top := 220;
  FChkStamp.Width := 200;
  FChkStamp.Caption := '字符印章（左键点击画布印上文字）';

  FChkWhite := TCheckBox.Create(Self);
  FChkWhite.Parent := Self;
  FChkWhite.Left := 412;
  FChkWhite.Top := 248;
  FChkWhite.Width := 200;
  FChkWhite.Caption := '白底透明';
  FChkWhite.Checked := True;

  FBtnPaste := TButton.Create(Self);
  FBtnPaste.Parent := Self;
  FBtnPaste.Caption := '粘贴位图';
  FBtnPaste.Left := 412;
  FBtnPaste.Top := 278;
  FBtnPaste.Width := 100;
  FBtnPaste.OnClick := DoPaste;
end;

procedure TFishPaintForm.StampText(const Text: string; X, Y: Integer);
var
  bmp: TBitmap;
  sx, sy: Integer;
  c: TColor;
  bx0, by0, bx1, by1, bw, bh, dw, dh, dx2, dy2, srcx, srcy: Integer;
  f: Single;
begin
  if Text = '' then
    Exit;
  bmp := TBitmap.Create;
  try
    bmp.PixelFormat := pf24bit;
    bmp.Width := 200;
    bmp.Height := 24;
    bmp.Canvas.Brush.Style := bsSolid;
    bmp.Canvas.Brush.Color := clBlack;
    bmp.Canvas.FillRect(Rect(0, 0, bmp.Width, bmp.Height));
    bmp.Canvas.Brush.Style := bsClear;
    bmp.Canvas.Font.Name := '宋体';
    bmp.Canvas.Font.Size := 9;
    bmp.Canvas.Font.Color := clWhite;
    bmp.Canvas.TextOut(0, 0, Text);

    { 找文字的像素包围盒 }
    bx0 := bmp.Width;
    by0 := bmp.Height;
    bx1 := -1;
    by1 := -1;
    for sy := 0 to bmp.Height - 1 do
      for sx := 0 to bmp.Width - 1 do
      begin
        c := bmp.Canvas.Pixels[sx, sy];
        if (GetRValue(c) + GetGValue(c) + GetBValue(c)) > 300 then
        begin
          if sx < bx0 then bx0 := sx;
          if sy < by0 then by0 := sy;
          if sx > bx1 then bx1 := sx;
          if sy > by1 then by1 := sy;
        end;
      end;
    if bx1 < bx0 then
      Exit;

    { 太大就整体缩小，保证能完整印进 32×32 画布 }
    bw := bx1 - bx0 + 1;
    bh := by1 - by0 + 1;
    f := 1.0;
    if bw > PAINT_W then
      f := PAINT_W / bw;
    if bh * f > PAINT_H then
      f := PAINT_H / bh;
    dw := Round(bw * f);
    dh := Round(bh * f);
    if dw < 1 then dw := 1;
    if dh < 1 then dh := 1;
    for dy2 := 0 to dh - 1 do
      for dx2 := 0 to dw - 1 do
      begin
        srcx := bx0 + (dx2 * bw) div dw;
        srcy := by0 + (dy2 * bh) div dh;
        c := bmp.Canvas.Pixels[srcx, srcy];
        if (GetRValue(c) + GetGValue(c) + GetBValue(c)) > 300 then
          if (X + dx2 >= 0) and (X + dx2 < PAINT_W) and (Y + dy2 >= 0) and (Y + dy2 < PAINT_H) then
            FColors[X + dx2, Y + dy2] := FCurColor;
      end;
  finally
    bmp.Free;
  end;
  FPaint.Invalidate;
end;
procedure TFishPaintForm.DoPaint(Sender: TObject);
var
  x, y: Integer;
begin
  with FPaint.Canvas do
  begin
    Brush.Color := clBlack;
    FillRect(Rect(0, 0, PAINT_W * PAINT_CELL, PAINT_H * PAINT_CELL));
    for y := 0 to PAINT_H - 1 do
      for x := 0 to PAINT_W - 1 do
        if FColors[x, y] >= 0 then
        begin
          Brush.Color := Color565ToTColor(FColors[x, y]);
          FillRect(Rect(x * PAINT_CELL, y * PAINT_CELL,
            (x + 1) * PAINT_CELL, (y + 1) * PAINT_CELL));
        end;
    Pen.Color := $00404040;
    for x := 0 to PAINT_W do
    begin
      MoveTo(x * PAINT_CELL, 0);
      LineTo(x * PAINT_CELL, PAINT_H * PAINT_CELL);
    end;
    for y := 0 to PAINT_H do
    begin
      MoveTo(0, y * PAINT_CELL);
      LineTo(PAINT_W * PAINT_CELL, y * PAINT_CELL);
    end;
  end;
end;

procedure TFishPaintForm.PutCell(X, Y: Integer);
var
  cx, cy: Integer;
begin
  if FPaint = nil then
    Exit;
  cx := X div PAINT_CELL;
  cy := Y div PAINT_CELL;
  if (cx < 0) or (cx >= PAINT_W) or (cy < 0) or (cy >= PAINT_H) then
    Exit;
  if FErase then
    FColors[cx, cy] := -1
  else
    FColors[cx, cy] := FCurColor;
  FPaint.Invalidate;
end;

procedure TFishPaintForm.DoMouseDown(Sender: TObject; Button: TMouseButton;
  Shift: TShiftState; X, Y: Integer);
begin
  if FChkStamp.Checked and (Button = mbLeft) then
  begin
    StampText(FEdText.Text, X div PAINT_CELL, Y div PAINT_CELL);
    Exit;
  end;
  FErase := Button = mbRight;
  FDown := True;
  PutCell(X, Y);
end;

procedure TFishPaintForm.DoMouseMove(Sender: TObject; Shift: TShiftState;
  X, Y: Integer);
begin
  if FDown then
    PutCell(X, Y);
end;

procedure TFishPaintForm.DoMouseUp(Sender: TObject; Button: TMouseButton;
  Shift: TShiftState; X, Y: Integer);
begin
  FDown := False;
end;

procedure TFishPaintForm.DoPalettePaint(Sender: TObject);
var
  i, col, row: Integer;
begin
  with FPalette.Canvas do
  begin
    Brush.Color := clBlack;
    FillRect(Rect(0, 0, FPalette.Width, FPalette.Height));
    for i := 0 to 15 do
    begin
      col := i mod 8;
      row := i div 8;
      Brush.Color := FPal[i];
      FillRect(Rect(col * 26, row * 26, col * 26 + 24, row * 26 + 24));
      Pen.Color := clGray;
      Rectangle(col * 26, row * 26, col * 26 + 24, row * 26 + 24);
      if i = FCur then
      begin
        Pen.Color := clWhite;
        Rectangle(col * 26, row * 26, col * 26 + 24, row * 26 + 24);
      end;
    end;
  end;
end;

procedure TFishPaintForm.DoPaletteDown(Sender: TObject; Button: TMouseButton;
  Shift: TShiftState; X, Y: Integer);
var
  i: Integer;
begin
  i := (X div 26) + (Y div 26) * 8;
  if (i >= 0) and (i <= 15) then
  begin
    FCur := i;
    FCurColor := PaintColorTo565(FPal[i]);
    FPalette.Invalidate;
  end;
end;

procedure TFishPaintForm.DoClear(Sender: TObject);
var
  x, y: Integer;
begin
  for y := 0 to PAINT_H - 1 do
    for x := 0 to PAINT_W - 1 do
      FColors[x, y] := -1;
  FPaint.Invalidate;
end;

procedure TFishPaintForm.DoOk(Sender: TObject);
begin
  ModalResult := mrOk;
end;

procedure TFishPaintForm.DoCancel(Sender: TObject);
begin
  ModalResult := mrCancel;
end;

function PaintColorTo565(c: TColor): Integer;
var
  r, g, b: Integer;
begin
  r := GetRValue(c);
  g := GetGValue(c);
  b := GetBValue(c);
  Result := ((r and $F8) shl 8) or ((g and $FC) shl 3) or (b shr 3);
end;

function Color565ToTColor(v: Integer): TColor;
var
  r, g, b: Integer;
begin
  r := (v shr 11) and 31;
  g := (v shr 5) and 63;
  b := v and 31;
  Result := RGB((r shl 3) or (r shr 2), (g shl 2) or (g shr 4), (b shl 3) or (b shr 2));
end;
procedure TFishPaintForm.LoadSprite(const Hex: string; W, H: Integer);
var
  pal565: array[0..15] of Integer;
  x, y, i, v, p: Integer;
begin
  if (W <> PAINT_W) or (H <> PAINT_H) then
    Exit;
  for y := 0 to PAINT_H - 1 do
    for x := 0 to PAINT_W - 1 do
    begin
      v := 0;
      p := (y * PAINT_W + x) * 4 + 1;
      if p + 3 <= Length(Hex) then
        v := StrToIntDef('$' + Copy(Hex, p, 4), 0);
      if v = 0 then
        FColors[x, y] := -1
      else
        FColors[x, y] := v;
    end;
  FPaint.Invalidate;
end;
function TFishPaintForm.NearestPal(c: TColor): Integer;
var
  i, r, g, b, pr, pg, pb, d, best: Integer;
begin
  r := GetRValue(c);
  g := GetGValue(c);
  b := GetBValue(c);
  Result := -1;
  best := MaxInt;
  for i := 0 to 15 do
  begin
    pr := GetRValue(FPal[i]);
    pg := GetGValue(FPal[i]);
    pb := GetBValue(FPal[i]);
    d := (r - pr) * (r - pr) + (g - pg) * (g - pg) + (b - pb) * (b - pb);
    if d < best then
    begin
      best := d;
      Result := i;
    end;
  end;
end;

procedure TFishPaintForm.DoPaste(Sender: TObject);
var
  bmp: TBitmap;
  x, y, x0, x1, y0, y1, sx, sy, cnt, sr, sg, sb: Integer;
  Line: PByte;
  c: TColor;
begin
  if not Clipboard.HasFormat(CF_BITMAP) then
  begin
    ShowMessage('剪贴板里没有位图');
    Exit;
  end;
  bmp := TBitmap.Create;
  try
    bmp.LoadFromClipboardFormat(CF_BITMAP, Clipboard.GetAsHandle(CF_BITMAP), 0);
    if (bmp.Width <= 0) or (bmp.Height <= 0) then
    begin
      ShowMessage('位图为空');
      Exit;
    end;
    bmp.PixelFormat := pf24bit;
    for y := 0 to PAINT_H - 1 do
      for x := 0 to PAINT_W - 1 do
      begin
        x0 := (x * bmp.Width) div PAINT_W;
        x1 := ((x + 1) * bmp.Width) div PAINT_W;
        if x1 <= x0 then
          x1 := x0 + 1;
        if x1 > bmp.Width then
          x1 := bmp.Width;
        y0 := (y * bmp.Height) div PAINT_H;
        y1 := ((y + 1) * bmp.Height) div PAINT_H;
        if y1 <= y0 then
          y1 := y0 + 1;
        if y1 > bmp.Height then
          y1 := bmp.Height;
        sr := 0;
        sg := 0;
        sb := 0;
        cnt := 0;
        for sy := y0 to y1 - 1 do
        begin
          Line := bmp.ScanLine[sy];
          for sx := x0 to x1 - 1 do
          begin
            sb := sb + Line[sx * 3];
            sg := sg + Line[sx * 3 + 1];
            sr := sr + Line[sx * 3 + 2];
            Inc(cnt);
          end;
        end;
        if cnt = 0 then
          FColors[x, y] := -1
        else
        begin
          c := RGB(sr div cnt, sg div cnt, sb div cnt);
          if FChkWhite.Checked and (GetRValue(c) >= 240) and (GetGValue(c) >= 240) and (GetBValue(c) >= 240) then
            FColors[x, y] := -1
          else
            FColors[x, y] := PaintColorTo565(c);
        end;
      end;
  finally
    bmp.Free;
  end;
  FPaint.Invalidate;
end;
function TFishPaintForm.GetPayload: RawByteString;
var
  x, y, idx, v, r, g, b: Integer;
  c: TColor;
begin
  SetLength(Result, 5 + PAINT_W * PAINT_H * 2);
  Result[1] := AnsiChar(Byte(FSlot and $FF));
  Result[2] := AnsiChar(Byte(PAINT_W));
  Result[3] := AnsiChar(Byte(PAINT_H));
  Result[4] := AnsiChar(Byte(FSizeLevel and $FF));
  Result[5] := #0;
  for y := 0 to PAINT_H - 1 do
    for x := 0 to PAINT_W - 1 do
    begin
      v := 0;
      if FColors[x, y] >= 0 then
        v := FColors[x, y] and $FFFF;
      idx := 6 + (y * PAINT_W + x) * 2;
      Result[idx] := AnsiChar(Byte(v and $FF));
      Result[idx + 1] := AnsiChar(Byte((v shr 8) and $FF));
    end;
end;

end.
