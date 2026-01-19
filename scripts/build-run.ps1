param(
    [string]$BuildDir = "build",
    [string]$Config = "Release",
    [string]$AsioSdkPath = $env:JUCE_ASIO_SDK
)

$sourceDir = Join-Path -Path $PSScriptRoot -ChildPath ".."
$artifactExe = Join-Path -Path $PSScriptRoot -ChildPath "..\$BuildDir\Transsampler_artefacts\$Config\Standalone\Transsampler.exe"
$runtimeExe = Join-Path -Path $PSScriptRoot -ChildPath "..\$BuildDir\Transsampler_artefacts\$Config\Standalone\Transsampler.runtime.exe"

if ($AsioSdkPath)
{
    cmake -S $sourceDir -B $BuildDir -DASIO_SDK_PATH="$AsioSdkPath"
}
else
{
    cmake -S $sourceDir -B $BuildDir
}

if ($LASTEXITCODE -ne 0)
{
    exit $LASTEXITCODE
}

cmake --build $BuildDir --config $Config
if ($LASTEXITCODE -ne 0)
{
    exit $LASTEXITCODE
}

@("Transsampler", "Transsampler.runtime") | ForEach-Object {
    $proc = Get-Process -Name $_ -ErrorAction SilentlyContinue
    if ($proc)
    {
        $proc | Stop-Process -Force
        $proc | Wait-Process -Timeout 5 -ErrorAction SilentlyContinue
    }
}

if (Test-Path $artifactExe)
{
    for ($i = 0; $i -lt 10; $i++)
    {
        try
        {
            Copy-Item -Force $artifactExe $runtimeExe
            break
        }
        catch
        {
            Start-Sleep -Milliseconds 200
        }
    }
}

if (Test-Path $runtimeExe)
{
    Start-Process -FilePath $runtimeExe
}
