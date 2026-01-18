param(
    [string]$BuildDir = "build",
    [string]$Config = "Release"
)

$exePath = Join-Path -Path $PSScriptRoot -ChildPath "..\$BuildDir\Transsampler_artefacts\$Config\Standalone\Transsampler.exe"
$wasRunning = $false

$proc = Get-Process -Name "Transsampler" -ErrorAction SilentlyContinue
if ($proc)
{
    $wasRunning = $true
    $proc | Stop-Process -Force
}

cmake --build $BuildDir --config $Config
if ($LASTEXITCODE -ne 0)
{
    exit $LASTEXITCODE
}

if ($wasRunning -and (Test-Path $exePath))
{
    Start-Process -FilePath $exePath
}
