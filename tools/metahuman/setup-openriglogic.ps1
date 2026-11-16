$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$destination = Join-Path $root 'third_party/openriglogic'
$commit = 'd3d329bbd6992ac38adc1c1b24203ceb998f75c0'
if (!(Test-Path -LiteralPath $destination)) {
    git clone --no-checkout --depth 1 --branch 5.8 https://github.com/EpicGames/OpenRigLogic.git $destination
    if ($LASTEXITCODE -ne 0) { throw 'OpenRigLogic clone failed' }
    git -C $destination fetch --depth 1 origin $commit
    if ($LASTEXITCODE -ne 0) { throw 'OpenRigLogic pinned revision fetch failed' }
    git -C $destination checkout --detach $commit
    if ($LASTEXITCODE -ne 0) { throw 'OpenRigLogic pinned checkout failed' }
}
$actual = git -C $destination rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $actual -ne $commit) {
    throw "OpenRigLogic must be pinned to $commit; refusing to overwrite existing source."
}
Write-Output "Verified OpenRigLogic $actual"
