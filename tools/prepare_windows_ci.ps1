# A Windows service runner does not inherit the interactive user's tool PATH.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Add-CiToolDirectory([string]$Directory) {
    if (-not (Test-Path -LiteralPath $Directory -PathType Container)) {
        throw "Missing CI tool directory: $Directory"
    }
    $env:PATH = "$Directory;$env:PATH"
    if ($env:GITHUB_PATH) {
        Add-Content -LiteralPath $env:GITHUB_PATH -Value $Directory -Encoding utf8
    }
}

$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if (-not $cmakeCommand) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $installation = & $vswhere -latest -products '*' `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $installation) {
        throw 'Visual Studio with the C++ toolchain is required on the Windows runner.'
    }
    Add-CiToolDirectory (Join-Path $installation 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin')
}

$pythonCommand = Get-Command python.exe -ErrorAction SilentlyContinue
if (-not $pythonCommand -or $pythonCommand.Source -match '\\WindowsApps\\') {
    $pythonInstallations = @(
        Get-ItemProperty 'HKLM:\SOFTWARE\Python\PythonCore\*\InstallPath' -ErrorAction SilentlyContinue
    )
    $pythonExecutable = $pythonInstallations |
        ForEach-Object {
            $executablePath = $_.PSObject.Properties['ExecutablePath']
            $versionKey = Split-Path (Split-Path $_.PSPath -Parent) -Leaf
            if ($executablePath -and $executablePath.Value -and
                (Test-Path -LiteralPath $executablePath.Value -PathType Leaf) -and
                $versionKey -match '^(\d+\.\d+(?:\.\d+)?)') {
                [pscustomobject]@{
                    ExecutablePath = $executablePath.Value
                    Version = [version]$Matches[1]
                }
            }
        } |
        Sort-Object Version -Descending |
        Select-Object -First 1 -ExpandProperty ExecutablePath
    if (-not $pythonExecutable) {
        throw 'Install Python for all users on the Windows runner.'
    }
    Add-CiToolDirectory (Split-Path -Parent $pythonExecutable)
}

foreach ($tool in @('cmake.exe', 'ctest.exe', 'python.exe')) {
    $command = Get-Command $tool -ErrorAction Stop
    & $command.Source --version
    if ($LASTEXITCODE -ne 0) {
        throw "$tool failed its version check."
    }
}
