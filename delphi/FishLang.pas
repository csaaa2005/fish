unit FishLang;

{ 语言配置：FishPC.ini 里 [UI] Lan=cn / en
  T(中文, English) 按当前语言返回对应文字。
  语言在启动时读取，改完重启程序生效。 }

interface

var
  GLang: string = 'cn';   // 'cn' = 中文, 'en' = English

function T(const CN, EN: string): string;
function IsEnglish: Boolean;

implementation

uses
  System.SysUtils;

function IsEnglish: Boolean;
begin
  Result := SameText(GLang, 'en');
end;

function T(const CN, EN: string): string;
begin
  if IsEnglish then
    Result := EN
  else
    Result := CN;
end;

end.
