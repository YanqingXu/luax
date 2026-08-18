$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

function Get-SingleReleaseIdentityMatch {
    param(
        [Parameter(Mandatory = $true)][string]$Text,
        [Parameter(Mandatory = $true)][string]$Pattern,
        [Parameter(Mandatory = $true)][string]$Label
    )

    $matches = [regex]::Matches($Text, $Pattern)
    if ($matches.Count -ne 1) {
        throw "Release identity requires exactly one $Label; found $($matches.Count)"
    }
    return $matches[0].Groups[1].Value
}

function Get-LuaxReleaseIdentity {
    param(
        [Parameter(Mandatory = $true)][string]$CMakeText,
        [Parameter(Mandatory = $true)][string]$VersionHeaderText
    )

    $projectVersion = Get-SingleReleaseIdentityMatch `
        -Text $CMakeText `
        -Pattern '(?m)^\s*project\(luax\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\s+LANGUAGES\s+CXX\s*\)\s*$' `
        -Label "CMake C++ project version"
    $majorText = Get-SingleReleaseIdentityMatch `
        -Text $VersionHeaderText `
        -Pattern '(?m)^\s*inline constexpr unsigned versionMajor\s*=\s*([0-9]+);\s*$' `
        -Label "C++ header major version"
    $minorText = Get-SingleReleaseIdentityMatch `
        -Text $VersionHeaderText `
        -Pattern '(?m)^\s*inline constexpr unsigned versionMinor\s*=\s*([0-9]+);\s*$' `
        -Label "C++ header minor version"
    $patchText = Get-SingleReleaseIdentityMatch `
        -Text $VersionHeaderText `
        -Pattern '(?m)^\s*inline constexpr unsigned versionPatch\s*=\s*([0-9]+);\s*$' `
        -Label "C++ header patch version"
    $headerVersion = Get-SingleReleaseIdentityMatch `
        -Text $VersionHeaderText `
        -Pattern '(?m)^\s*inline constexpr std::string_view version\s*=\s*"([^"]+)";\s*$' `
        -Label "C++ header string version"

    $componentVersion = "$majorText.$minorText.$patchText"
    if ($componentVersion -cne $headerVersion) {
        throw "Header component version $componentVersion does not match version $headerVersion"
    }
    if ($headerVersion -cne $projectVersion) {
        throw "Header version $headerVersion does not match CMake project version $projectVersion"
    }

    return [pscustomobject][ordered]@{
        ProjectVersion = $projectVersion
    }
}

Export-ModuleMember -Function Get-LuaxReleaseIdentity
