param(
    [string]$IdfPath = '',
    [Parameter(Mandatory = $true)][string]$Python,
    [string]$BuildPath = '',
    [string]$ToolsPath = '',
    [string[]]$ExtraSdkconfigDefaults = @(),
    [switch]$BleTrial
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
if (!$IdfPath) { $IdfPath = Join-Path $repoRoot '.tools/idf544' }
if (!$ToolsPath) { $ToolsPath = Join-Path $repoRoot '.tools/idf544-tools' }
if (!$BuildPath) { $BuildPath = Join-Path $repoRoot '.local/firmware-build' }
$IdfPath = (Resolve-Path -LiteralPath $IdfPath).Path
$Python = (Resolve-Path -LiteralPath $Python).Path
$BuildPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildPath)
$ToolsPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ToolsPath)
$defaults = @()
if ($ExtraSdkconfigDefaults.Count) {
    $defaults += (Join-Path $repoRoot 'firmware/sdkconfig.defaults')
    foreach ($candidate in $ExtraSdkconfigDefaults) {
        $resolved = (Resolve-Path -LiteralPath $candidate).Path
        if (!(Test-Path -LiteralPath $resolved -PathType Leaf)) { throw "Not a defaults file: $resolved" }
        $defaults += $resolved
    }
}
# ESP-IDF requires project and SDK paths without spaces. Keep tool/build paths
# under the same constraint to avoid Windows compiler-name shortening.
foreach ($path in (@($repoRoot, $IdfPath, $ToolsPath, $BuildPath) + $defaults)) {
    if ($path -match '\s') {
        throw "ESP-IDF build paths must not contain whitespace: $path"
    }
}
$env:IDF_PATH = $IdfPath
$env:IDF_TOOLS_PATH = $ToolsPath
# Let the selected SDK/tools resolve their own venv, not an earlier shell export.
$env:IDF_PYTHON_ENV_PATH = $null

# Parse the official export format; do not evaluate generated shell code.
$exports = & $Python (Join-Path $IdfPath 'tools/idf_tools.py') export --format key-value
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
foreach ($entry in $exports) {
    if ($entry -notmatch '^([A-Za-z_][A-Za-z0-9_]*)=(.*)$') {
        throw "Unexpected ESP-IDF environment export: $entry"
    }
    $variableName = $Matches[1]
    $variableValue = $Matches[2]
    if ($variableName -eq 'PATH') { $variableValue = $variableValue.Replace('%PATH%', $env:PATH) }
    [Environment]::SetEnvironmentVariable($variableName, $variableValue, 'Process')
}

$arguments = @(
    (Join-Path $IdfPath 'tools/idf.py'),
    '-C', (Join-Path $repoRoot 'firmware'),
    '-B', $BuildPath,
    '-D', 'IDF_TARGET=esp32s3',
    '-D', ('SDKCONFIG=' + (Join-Path $BuildPath 'sdkconfig'))
)
if ($defaults.Count) { $arguments += @('-D', ('SDKCONFIG_DEFAULTS=' + ($defaults -join ';'))) }
$arguments += @('-D', ('CSOS_BLE_TRIAL_BUILD=' + $(if($BleTrial){'ON'}else{'OFF'})))
$arguments += 'build'
& $Python @arguments
exit $LASTEXITCODE
