param([Parameter(Mandatory=$true)][string]$Workspace,[switch]$Desktop,[string]$Adb,[string]$Serial,[string]$Bind="127.0.0.1",[int]$Port=8767,[string]$Cert,[string]$Key)
$ErrorActionPreference="Stop"
$cmd=@("-3",(Join-Path $PSScriptRoot "bridge.py"),"--workspace",$Workspace,"--bind",$Bind,"--port",$Port)
if($Desktop){$cmd += "--desktop"}
if($Adb -or $Serial){if(!$Adb -or !$Serial){throw "ADB requires both -Adb and -Serial"};$cmd += @("--adb",$Adb,"--serial",$Serial)}
if($Cert -or $Key){if(!$Cert -or !$Key){throw "TLS requires both -Cert and -Key"};$cmd += @("--cert",$Cert,"--key",$Key)}
& py @cmd
