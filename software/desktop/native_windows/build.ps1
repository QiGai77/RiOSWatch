param([string]$Out="RiOSDesktop-Native.exe")
$ErrorActionPreference="Stop"
$framework=Join-Path $env:windir "Microsoft.NET\Framework64\v4.0.30319"
$csc=Join-Path $framework "csc.exe"
$wpf=Join-Path $framework "WPF"
$refs=@("$wpf\PresentationFramework.dll","$wpf\PresentationCore.dll","$wpf\WindowsBase.dll","$framework\System.Xaml.dll","$framework\System.Net.Http.dll","$framework\System.Web.Extensions.dll","$framework\System.Windows.Forms.dll","$framework\System.Data.dll")
foreach($r in $refs){if(!(Test-Path $r)){throw "Missing WPF reference: $r"}}
$argsList=@("/nologo","/target:winexe","/platform:x64","/optimize+","/codepage:65001","/out:$Out")+($refs|ForEach-Object {"/reference:$_"})+@((Join-Path $PSScriptRoot "RiOSNative.cs"))
& $csc @argsList
if($LASTEXITCODE -ne 0){throw "C# build failed"}
