unit FishCapture;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, Vcl.Graphics, Vcl.Imaging.jpeg;

{ 截屏并编码成 JPEG。
  Full=True : 整个主屏等比缩放到 Res×Res（黑边）
  Full=False: 从 (SrcX, SrcY) 起取 240×240 缩放到 Res×Res }
function CaptureJpeg(Res: Integer; Full: Boolean; Quality: Integer;
  SrcX: Integer = 0; SrcY: Integer = 0): TMemoryStream;

implementation

function CaptureJpeg(Res: Integer; Full: Boolean; Quality: Integer;
  SrcX: Integer = 0; SrcY: Integer = 0): TMemoryStream;
var
  srcBmp, dstBmp: TBitmap;
  ScreenDC, DstDC: HDC;
  W, H: Integer;
  jpg: TJPEGImage;
  dw, dh, ox, oy: Integer;
  r: TRect;
begin
  Result := TMemoryStream.Create;
  srcBmp := TBitmap.Create;
  dstBmp := TBitmap.Create;
  jpg := TJPEGImage.Create;
  try
    srcBmp.PixelFormat := pf24bit;
    dstBmp.PixelFormat := pf24bit;

    if Full then
    begin
      W := GetSystemMetrics(SM_CXSCREEN);
      H := GetSystemMetrics(SM_CYSCREEN);
    end
    else
    begin
      W := 240;
      H := 240;
    end;

    if W < 1 then W := 1;
    if H < 1 then H := 1;

    srcBmp.SetSize(W, H);
    ScreenDC := GetDC(0);
    try
      if Full then
        BitBlt(srcBmp.Canvas.Handle, 0, 0, W, H, ScreenDC, 0, 0, SRCCOPY)
      else
        BitBlt(srcBmp.Canvas.Handle, 0, 0, W, H, ScreenDC, SrcX, SrcY, SRCCOPY);
    finally
      ReleaseDC(0, ScreenDC);
    end;

    dstBmp.SetSize(Res, Res);
    DstDC := dstBmp.Canvas.Handle;

    if Full then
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
    end
    else
    begin
      SetStretchBltMode(DstDC, HALFTONE);
      SetBrushOrgEx(DstDC, 0, 0, nil);
      StretchBlt(DstDC, 0, 0, Res, Res, srcBmp.Canvas.Handle, 0, 0, W, H, SRCCOPY);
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

end.
