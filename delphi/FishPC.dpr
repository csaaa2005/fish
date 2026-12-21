program FishPC;

uses
  Vcl.Forms,
  FishPCMain in 'FishPCMain.pas' {FormMain},
  FishPaint in 'FishPaint.pas',
  FishAsr in 'FishAsr.pas',
  FishVideo in 'FishVideo.pas';

{$R *.res}

begin
  Application.Initialize;
  Application.MainFormOnTaskbar := True;
  Application.Title := 'Fish 副屏';
  Application.CreateForm(TFormMain, FormMain);
  Application.Run;
end.
