unit FishAsr;

interface

uses
  Winapi.Windows, System.SysUtils, System.Classes, Vcl.Graphics, Vcl.Controls,
  Vcl.Forms, Vcl.Dialogs, Vcl.StdCtrls;

type
  TFishAsrForm = class(TForm)
  private
    FcbProv: TComboBox;
    FEdUrl: TEdit;
    FEdKey: TEdit;
    FEdSecret: TEdit;
    FEdModel: TEdit;
    FEdLang: TEdit;
    FMemo: TMemo;
    FChkEn: TCheckBox;
    FBtnOk: TButton;
    FBtnCancel: TButton;
    procedure DoOk(Sender: TObject);
    procedure DoProvChange(Sender: TObject);
  public
    constructor Create(AOwner: TComponent); override;
    procedure LoadFromConfig(const Cfg: string);
    function CmdList: string;
    function CfgString: string;
    function GetEnabled: Boolean;
    property Enabled: Boolean read GetEnabled;
  end;

implementation

constructor TFishAsrForm.Create(AOwner: TComponent);
var
  lbl: TLabel;
begin
  inherited CreateNew(AOwner);
  Caption := '联网语音识别设置';
  BorderStyle := bsDialog;
  Position := poScreenCenter;
  ClientWidth := 620;
  ClientHeight := 430;

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 16;
  lbl.Caption := '供应商';
  FcbProv := TComboBox.Create(Self);
  FcbProv.Parent := Self;
  FcbProv.Left := 100;
  FcbProv.Top := 12;
  FcbProv.Width := 220;
  FcbProv.Style := csDropDownList;
  FcbProv.Items.Add('OpenAI 兼容（Whisper API 等）');
  FcbProv.Items.Add('百度短语音识别');
  FcbProv.ItemIndex := 0;
  FcbProv.OnChange := DoProvChange;

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 50;
  lbl.Caption := '接口地址';
  FEdUrl := TEdit.Create(Self);
  FEdUrl.Parent := Self;
  FEdUrl.Left := 100;
  FEdUrl.Top := 46;
  FEdUrl.Width := 500;
  FEdUrl.Text := 'https://api.openai.com/v1/audio/transcriptions';

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 82;
  lbl.Caption := 'API Key';
  FEdKey := TEdit.Create(Self);
  FEdKey.Parent := Self;
  FEdKey.Left := 100;
  FEdKey.Top := 78;
  FEdKey.Width := 500;
  FEdKey.PasswordChar := '*';

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 114;
  lbl.Caption := 'Secret Key';
  FEdSecret := TEdit.Create(Self);
  FEdSecret.Parent := Self;
  FEdSecret.Left := 100;
  FEdSecret.Top := 110;
  FEdSecret.Width := 500;
  FEdSecret.PasswordChar := '*';

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 148;
  lbl.Caption := '模型';
  FEdModel := TEdit.Create(Self);
  FEdModel.Parent := Self;
  FEdModel.Left := 100;
  FEdModel.Top := 144;
  FEdModel.Width := 120;
  FEdModel.Text := 'whisper-1';

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 236;
  lbl.Top := 148;
  lbl.Caption := '语言';
  FEdLang := TEdit.Create(Self);
  FEdLang.Parent := Self;
  FEdLang.Left := 280;
  FEdLang.Top := 144;
  FEdLang.Width := 60;
  FEdLang.Text := 'zh';

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 186;
  lbl.Caption := '语音指令';
  FMemo := TMemo.Create(Self);
  FMemo.Parent := Self;
  FMemo.Left := 100;
  FMemo.Top := 178;
  FMemo.Width := 500;
  FMemo.Height := 80;
  FMemo.Lines.Add('喂鱼=feed');

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 262;
  lbl.Width := 590;
  lbl.AutoSize := False;
  lbl.Caption := '每行一个：关键词=动作（feed 喂鱼 / startle 受惊 / sleep 睡觉 / wake 醒来）';

  FChkEn := TCheckBox.Create(Self);
  FChkEn.Parent := Self;
  FChkEn.Left := 100;
  FChkEn.Top := 288;
  FChkEn.Width := 400;
  FChkEn.Caption := '启用联网语音识别（听到指令自动执行）';
  FChkEn.Checked := False;

  lbl := TLabel.Create(Self);
  lbl.Parent := Self;
  lbl.Left := 12;
  lbl.Top := 316;
  lbl.Width := 590;
  lbl.Height := 54;
  lbl.AutoSize := False;
  lbl.WordWrap := True;
  lbl.Caption := '说明：OpenAI 兼容 = URL 填完整转录接口、Key 填 Bearer 密钥、模型如 whisper-1；百度 = Key 填 API Key、Secret 填 Secret Key（模型/语言不用填）。';
  FBtnOk := TButton.Create(Self);
  FBtnOk.Parent := Self;
  FBtnOk.Caption := '应用并发送';
  FBtnOk.Left := 100;
  FBtnOk.Top := 388;
  FBtnOk.Width := 100;
  FBtnOk.OnClick := DoOk;

  FBtnCancel := TButton.Create(Self);
  FBtnCancel.Parent := Self;
  FBtnCancel.Caption := '取消';
  FBtnCancel.Left := 210;
  FBtnCancel.Top := 388;
  FBtnCancel.Width := 80;
  FBtnCancel.ModalResult := mrCancel;
end;


procedure TFishAsrForm.DoProvChange(Sender: TObject);
const
  URL_OPENAI = 'https://api.openai.com/v1/audio/transcriptions';
  URL_BAIDU  = 'https://vop.baidu.com/server_api';
begin
  if (FEdUrl.Text = '') or (FEdUrl.Text = URL_OPENAI) or (FEdUrl.Text = URL_BAIDU) then
  begin
    if FcbProv.ItemIndex = 1 then
      FEdUrl.Text := URL_BAIDU
    else
      FEdUrl.Text := URL_OPENAI;
  end;
end;
procedure TFishAsrForm.DoOk(Sender: TObject);
begin
  ModalResult := mrOk;
end;

procedure TFishAsrForm.LoadFromConfig(const Cfg: string);
var
  parts: array[0..7] of string;
  i, k, p: Integer;
begin
  k := 0;
  p := 1;
  for i := 1 to Length(Cfg) do
    if Cfg[i] = '|' then
    begin
      if k < 8 then
        parts[k] := Copy(Cfg, p, i - p);
      Inc(k);
      p := i + 1;
    end;
  if k < 8 then
    parts[k] := Copy(Cfg, p, Length(Cfg) - p + 1);
  Inc(k);
  if k >= 8 then
  begin
    FChkEn.Checked := parts[0] = '1';
    FcbProv.ItemIndex := StrToIntDef(parts[1], 0);
    FEdUrl.Text := parts[2];
    FEdKey.Text := parts[3];
    FEdSecret.Text := parts[4];
    FEdModel.Text := parts[5];
    FEdLang.Text := parts[6];
    FMemo.Lines.Text := StringReplace(parts[7], ';', #13#10, [rfReplaceAll]);
  end;
end;


function TFishAsrForm.GetEnabled: Boolean;
begin
  Result := FChkEn.Checked;
end;

function TFishAsrForm.CmdList: string;
var
  i: Integer;
  line: string;
begin
  Result := '';
  for i := 0 to FMemo.Lines.Count - 1 do
  begin
    line := Trim(FMemo.Lines[i]);
    if line = '' then
      Continue;
    if Result <> '' then
      Result := Result + ';';
    Result := Result + line;
  end;
end;
function TFishAsrForm.CfgString: string;
begin
  Result := Format('%d|%s|%s|%s|%s|%s|%s',
    [FcbProv.ItemIndex, FEdUrl.Text, FEdKey.Text, FEdSecret.Text,
     FEdModel.Text, FEdLang.Text, CmdList]);
end;

end.
