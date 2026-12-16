unit FishCapture;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, Vcl.Graphics, Vcl.Imaging.jpeg;

var
  { 公共选项：True = 直接拉伸变形填满 Res×Res（不保持原比例）；False = 等比缩放 + 黑边 }
  GStretchImage: Boolean = False;

{ 截取屏幕上的任意矩形 SrcRect，等比缩放到 Res×Res（黑边）并编码成 JPEG }
function CaptureJpegRect(Res, Quality: Integer;
  const SrcRect: TRect): TMemoryStream;

{ 兼容旧接口：
  Full=True : 整个主屏等比缩放到 Res×Res（黑边）
  Full=False: 从 (SrcX, SrcY) 起取 240×240 缩放到 Res×Res }
function CaptureJpeg(Res: Integer; Full: Boolean; Quality: Integer;
  SrcX: Integer = 0; SrcY: Integer = 0): TMemoryStream;

implementation

function CaptureJpegRect(Res, Quality: Integer;
  const SrcRect: TRect): TMemoryStream;
var
  srcBmp, dstBmp: TBitmap;
  ScreenDC, DstDC: HDC;
  W, H: Integer;
  jpg: TJPEGImage;
  dw, dh, ox, oy: Integer;
  r: TRect;
begin
  Result := TMemoryStream.Create;

  W := SrcRect.Right - SrcRect.Left;
  H := SrcRect.Bottom - SrcRect.Top;
  if W < 1 then W := 1;
  if H < 1 then H := 1;

  srcBmp := TBitmap.Create;
  dstBmp := TBitmap.Create;
  jpg := TJPEGImage.Create;
  try
    srcBmp.PixelFormat := pf24bit;
    dstBmp.PixelFormat := pf24bit;

    srcBmp.SetSize(W, H);
    ScreenDC := GetDC(0);
    try
      BitBlt(srcBmp.Canvas.Handle, 0, 0, W, H, ScreenDC,
        SrcRect.Left, SrcRect.Top, SRCCOPY);
    finally
      ReleaseDC(0, ScreenDC);
    end;

    dstBmp.SetSize(Res, Res);
    DstDC := dstBmp.Canvas.Handle;

    if GStretchImage then
    begin
      // 公共选项：直接拉伸变形，填满 Res×Res（不保持比例）
      SetStretchBltMode(DstDC, HALFTONE);
      SetBrushOrgEx(DstDC, 0, 0, nil);
      StretchBlt(DstDC, 0, 0, Res, Res, srcBmp.Canvas.Handle, 0, 0, W, H, SRCCOPY);
    end
    else
    begin
      // 黑底 + 等比缩放居中
      SetRect(r, 0, 0, Res, Res);
      FillRect(DstDC, r, GetStockObject(BLACK_BRUSH));

      dw := Res;
      dh := MulDiv(H, Res, W);
      if dh > Res then
      begin
        dh := Res;
        dw := MulDiv(W, Res, H);
      end;
      if dw < 1 then dw := 1;
      if dh < 1 then dh := 1;
      ox := (Res - dw) div 2;
      oy := (Res - dh) div 2;

      SetStretchBltMode(DstDC, HALFTONE);
      SetBrushOrgEx(DstDC, 0, 0, nil);
      StretchBlt(DstDC, ox, oy, dw, dh, srcBmp.Canvas.Handle, 0, 0, W, H, SRCCOPY);
    end;

    jpg.Assign(dstBmp);
    jpg.CompressionQuality := Quality;
    jpg.SaveToStream(Result);
    Result.Position := 0;
  finally
    jpg.Free;
    dstBmp.Free;
    srcBmp.Free;
  end;
end;

function CaptureJpeg(Res: Integer; Full: Boolean; Quality: Integer;
  SrcX: Integer = 0; SrcY: Integer = 0): TMemoryStream;
var
  r: TRect;
begin
  if Full then
    r := Rect(0, 0, GetSystemMetrics(SM_CXSCREEN),
      GetSystemMetrics(SM_CYSCREEN))
  else
    r := Rect(SrcX, SrcY, SrcX + 240, SrcY + 240);
  Result := CaptureJpegRect(Res, Quality, r);
end;

end.
