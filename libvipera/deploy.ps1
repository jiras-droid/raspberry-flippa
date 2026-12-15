<#
.SYNOPSIS
  deploy.ps1 - Windows PowerShell version of deploy.sh. Uses the OpenSSH
  client built into Windows 10/11 (ssh.exe / scp.exe).

.EXAMPLE
  .\deploy.ps1 hello-stub
  .\deploy.ps1 -All
  .\deploy.ps1 -Rollback hello-stub
  .\deploy.ps1 -Remove hello-stub
  $env:VIPERA_HOST = "192.168.1.50"; .\deploy.ps1 hello-stub

  Build the bundles first (WSL2 or Docker, see docs/08-build-deploy-update.md).
  If scripts are blocked: Set-ExecutionPolicy -Scope CurrentUser RemoteSigned
#>
param(
  [Parameter(Position = 0, ValueFromRemainingArguments = $true)] [string[]] $Names,
  [switch] $All,
  [string] $Rollback,
  [string] $Remove
)
$ErrorActionPreference = "Stop"
$HostName = if ($env:VIPERA_HOST) { $env:VIPERA_HOST } else { "vipera.local" }
$User     = if ($env:VIPERA_USER) { $env:VIPERA_USER } else { "vipera" }
$Port     = if ($env:VIPERA_PORT) { $env:VIPERA_PORT } else { "22" }
$Target   = "$User@$HostName"
$Remote   = "/data/modules"
$Out      = Join-Path $PSScriptRoot "out"

function Invoke-Remote([string] $cmd) {
  & ssh -p $Port -o ConnectTimeout=8 $Target $cmd
  if ($LASTEXITCODE -ne 0) { throw "ssh failed ($LASTEXITCODE): $cmd" }
}

function Deploy-One([string] $name) {
  $src = Join-Path $Out $name
  if (-not (Test-Path (Join-Path $src "module.so"))) { throw "not built: $src (run build.sh $name)" }
  Write-Host "== deploy $name -> ${Target}:$Remote/$name"
  Invoke-Remote "rm -rf $Remote/.incoming-$name && mkdir -p $Remote/.incoming-$name $Remote/.backup"
  $files = Get-ChildItem $src | ForEach-Object { $_.FullName }   # files + web/ folder
  & scp -q -r -P $Port -o ConnectTimeout=8 @files "${Target}:$Remote/.incoming-$name/"
  if ($LASTEXITCODE -ne 0) { throw "scp failed" }
  Invoke-Remote ("set -e; viperactl stop $name >/dev/null 2>&1 || true; sleep 1; " +
    "if [ -d $Remote/$name ]; then rm -rf $Remote/.backup/$name; mv $Remote/$name $Remote/.backup/$name; fi; " +
    "mv $Remote/.incoming-$name $Remote/$name")
}

if ($Rollback) {
  Invoke-Remote ("set -e; test -d $Remote/.backup/$Rollback; viperactl stop $Rollback >/dev/null 2>&1 || true; sleep 1; " +
    "rm -rf $Remote/.broken-$Rollback; if [ -d $Remote/$Rollback ]; then mv $Remote/$Rollback $Remote/.broken-$Rollback; fi; " +
    "mv $Remote/.backup/$Rollback $Remote/$Rollback; echo rolled back $Rollback")
} elseif ($Remove) {
  Invoke-Remote "viperactl stop $Remove >/dev/null 2>&1 || true; sleep 1; rm -rf $Remote/$Remove && echo removed $Remove"
} elseif ($All) {
  Get-ChildItem -Directory $Out | Where-Object { $_.Name -notlike "test-*" } | ForEach-Object { Deploy-One $_.Name }
} elseif ($Names) {
  foreach ($n in $Names) { Deploy-One $n }
} else {
  Get-Help $MyInvocation.MyCommand.Path -Detailed; exit 2
}
Invoke-Remote "viperactl rescan && viperactl list"
