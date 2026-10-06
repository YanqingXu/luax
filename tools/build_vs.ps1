param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug",
    [ValidateSet("Runtime", "CLI", "Compiler")]
    [string]$Target = "CLI",
    [ValidateSet("Build", "Clean", "Rebuild")]
    [string]$Action = "Build"
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

$sourceRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))
$buildRoot = Join-Path $sourceRoot "build-vs"
[string[]]$selectedTargets = switch ($Target) {
    "Runtime" { @("luax_runtime", "luax_development_runtime") }
    "CLI" { @("luax_cli") }
    "Compiler" { @("luax_compiler_tool") }
}
$outputNames = @{
    luax_runtime = "luax_runtime.lib"
    luax_development_runtime = "luax_development_runtime.lib"
    luax_cli = "luax.exe"
    luax_compiler_tool = "luaxc.exe"
}

function Clear-SelectedTargetOutputs {
    # Shared dependencies and other wrappers remain built during Solution Rebuild.
    $buildPrefix = [IO.Path]::GetFullPath($buildRoot).TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    foreach ($selected in $selectedTargets) {
        $output = Join-Path $buildRoot "$Configuration/$($outputNames[$selected])"
        $objectDirectory = Join-Path $buildRoot "CMakeFiles/$selected.dir/$Configuration"
        $paths = @($output, $objectDirectory)
        if ($selected -eq "luax_cli" -or $selected -eq "luax_compiler_tool") {
            $outputStem = [IO.Path]::GetFileNameWithoutExtension($output)
            $paths += Join-Path $buildRoot "$Configuration/$outputStem.pdb"
            $paths += Join-Path $buildRoot "$Configuration/$outputStem.ilk"
        }
        foreach ($path in $paths) {
            $absolute = [IO.Path]::GetFullPath($path)
            if (-not $absolute.StartsWith($buildPrefix, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Refusing to clean a path outside $buildRoot`: $absolute"
            }
            if (Test-Path -LiteralPath $absolute) {
                Remove-Item -LiteralPath $absolute -Recurse -Force
            }
        }
    }
}

if ($Action -eq "Clean") {
    Clear-SelectedTargetOutputs
    return
}

Import-Module (Join-Path $PSScriptRoot "visual_studio_environment.psm1") -Force
$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
$bootstrapCMake = if ($null -ne $cmakeCommand) { $cmakeCommand.Source } else { "cmake.exe" }
$installation = if (-not [string]::IsNullOrWhiteSpace($env:VSINSTALLDIR)) {
    [IO.Path]::GetFullPath($env:VSINSTALLDIR)
} else {
    Find-LuaCppVisualStudioInstallation -CMakeExecutable $bootstrapCMake
}
$bundledCMake = Join-Path $installation "Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
$cmake = if (Test-Path -LiteralPath $bundledCMake -PathType Leaf) { $bundledCMake } else { $bootstrapCMake }
Import-LuaCppVisualStudioDeveloperEnvironment -CMakeExecutable $cmake

$configureArguments = @(
    "-S", $sourceRoot, "-B", $buildRoot, "-G", "Ninja Multi-Config",
    "-DCMAKE_CONFIGURATION_TYPES=Debug;Release",
    "-DLUA_CPP_BUILD_TOOLS=ON", "-DLUA_CPP_BUILD_TESTS=OFF",
    "-DBUILD_TESTING=OFF", "-DLUA_CPP_BUILD_FUZZERS=OFF"
)
$bundledNinja = Join-Path $installation "Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe"
if (Test-Path -LiteralPath $bundledNinja -PathType Leaf) {
    $configureArguments += "-DCMAKE_MAKE_PROGRAM=$bundledNinja"
}
& $cmake @configureArguments
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Action -eq "Rebuild") {
    Clear-SelectedTargetOutputs
}
& $cmake --build $buildRoot --config $Configuration --target @selectedTargets --parallel 6
exit $LASTEXITCODE
