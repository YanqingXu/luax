$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$repository = (Resolve-Path -LiteralPath (Split-Path -Parent $PSScriptRoot)).Path
Import-Module (Join-Path $PSScriptRoot "release_identity.psm1") -Force

$cmake = Get-Content -Raw -LiteralPath (Join-Path $repository "CMakeLists.txt")
$header = Get-Content -Raw -LiteralPath (Join-Path $repository "include/luax/Version.hpp")
$identity = Get-LuaxReleaseIdentity -CMakeText $cmake -VersionHeaderText $header
if ($identity.ProjectVersion -cne "0.1.0") {
    throw "Tracked Luax release identity is not version 0.1.0"
}

$negativeCases = @(
    @{
        Name = "component mismatch"
        CMake = $cmake
        Header = $header.Replace("versionPatch = 0", "versionPatch = 9")
    },
    @{
        Name = "header string mismatch"
        CMake = $cmake
        Header = $header.Replace('version = "0.1.0"', 'version = "9.9.9"')
    },
    @{
        Name = "CMake version mismatch"
        CMake = $cmake.Replace("project(luax VERSION 0.1.0", "project(luax VERSION 2.0.0")
        Header = $header
    },
    @{
        Name = "duplicate version declaration"
        CMake = $cmake
        Header = $header + "`ninline constexpr std::string_view version = `"0.1.0`";`n"
    }
)

foreach ($case in $negativeCases) {
    $failedClosed = $false
    try {
        Get-LuaxReleaseIdentity -CMakeText $case.CMake -VersionHeaderText $case.Header | Out-Null
    }
    catch {
        $failedClosed = $true
    }
    if (-not $failedClosed) {
        throw "Release identity negative case did not fail closed: $($case.Name)"
    }
}

Write-Host "Luax release identity contract tests passed ($($negativeCases.Count) negative cases)."
