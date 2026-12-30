param([Parameter(Mandatory = $true)][string]$Python)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot
$sdk = Join-Path $repoRoot '.tools/idf544'
$tools = Join-Path $repoRoot '.tools/idf544-tools'
$expectedCommit = '296b6eab9445fd720e71aecab961e2d3fbca9944'
$expectedTag = 'c8a0a8adecf3783260ff4a585d83b5f7331ef496'
$Python = (Resolve-Path -LiteralPath $Python).Path
foreach ($path in @($repoRoot, $sdk, $tools)) {
    if ($path -match '\s') { throw "ESP-IDF paths must not contain whitespace: $path" }
}
function Check-NativeExit([string]$step) {
    if ($LASTEXITCODE -ne 0) { throw "$step failed with exit $LASTEXITCODE" }
}
# The official installer refuses to create its environment from another venv.
# Resolve its base interpreter rather than modifying the caller's environment.
$basePython = & $Python -c 'import sys; print(sys._base_executable)'
Check-NativeExit 'Resolve base Python'
if (!(Test-Path -LiteralPath $basePython -PathType Leaf)) { throw 'Base Python is unavailable.' }
$componentChanges = & git -C $repoRoot status --porcelain --untracked-files=no --ignore-submodules=none -- firmware/components/M5GFX firmware/components/M5Unified
Check-NativeExit 'Inspect pinned M5Stack components'
if ($componentChanges) { throw 'M5Stack components have local changes; refusing to alter them.' }
& git -C $repoRoot -c http.version=HTTP/1.1 submodule update --init --recursive --jobs 4
Check-NativeExit 'Initialize pinned M5Stack components'
$projectSubmodules = & git -C $repoRoot submodule status --recursive
Check-NativeExit 'Verify project submodules'
if ($projectSubmodules -match '^[+U-]') { throw 'Project submodules differ from the recorded commits.' }
New-Item -ItemType Directory -Path (Join-Path $repoRoot '.tools') -Force | Out-Null
if (!(Test-Path -LiteralPath $sdk)) {
    & git -c http.version=HTTP/1.1 -c core.longpaths=true clone --branch v5.4.4 --depth 1 --recursive --shallow-submodules --jobs 4 https://github.com/espressif/esp-idf.git $sdk
    Check-NativeExit 'Clone official ESP-IDF'
}
$commit = & git -C $sdk rev-parse HEAD
Check-NativeExit 'Read SDK commit'
$tag = & git -C $sdk rev-parse refs/tags/v5.4.4
Check-NativeExit 'Read SDK tag'
if ($commit -ne $expectedCommit -or $tag -ne $expectedTag) {
    throw 'Existing SDK differs from the pinned official release; refusing to replace it.'
}
$changes = & git -C $sdk status --porcelain --untracked-files=no
Check-NativeExit 'Inspect SDK worktree'
if ($changes) { throw 'SDK has local changes; refusing to alter it.' }
& git -C $sdk -c http.version=HTTP/1.1 -c core.longpaths=true submodule update --init --recursive --depth 1 --jobs 4
Check-NativeExit 'Initialize pinned submodules'
$submodules = & git -C $sdk submodule status --recursive
Check-NativeExit 'Verify submodule identities'
if ($submodules -match '^[+U-]') { throw 'SDK submodules are incomplete or differ from the release.' }
$env:IDF_PATH = $sdk
$env:IDF_TOOLS_PATH = $tools
# Prevent an exported older SDK environment from redirecting installation into it.
$env:IDF_PYTHON_ENV_PATH = $null
& $basePython (Join-Path $sdk 'tools/idf_tools.py') install --targets esp32s3
Check-NativeExit 'Install official ESP32-S3 tools'
& $basePython (Join-Path $sdk 'tools/idf_tools.py') install-python-env
Check-NativeExit 'Install official SDK Python environment'
$evidence = Join-Path $repoRoot '.local'
New-Item -ItemType Directory -Path $evidence -Force | Out-Null
$submodules | Set-Content -LiteralPath (Join-Path $evidence 'idf544-submodule-identities.txt')
$projectSubmodules | Set-Content -LiteralPath (Join-Path $evidence 'idf544-project-submodule-identities.txt')
[ordered]@{ version='5.4.4'; commit=$commit; tag=$tag; sdk=$sdk; tools=$tools; base_python=$basePython } |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $evidence 'idf544-installation.json')
Write-Output 'Official ESP-IDF 5.4.4 and ESP32-S3 tools installed.'
