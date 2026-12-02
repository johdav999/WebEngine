# Install the studio server for the current interactive Windows user.
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$python = Join-Path $repo '.tools/a2f-client/Scripts/pythonw.exe'
$pythonConsole = Join-Path $repo '.tools/a2f-client/Scripts/python.exe'
$site = Join-Path $repo 'build/web-release/facial-site'
$script = Join-Path $repo 'tools/audio2face/local_studio.py'
$name = 'WebEngine Facial Studio'
$description = 'WebEngine loopback facial studio and on-demand Audio2Face bridge'

if (-not (Test-Path -LiteralPath $python -PathType Leaf)) {
    throw 'Set up the Audio2Face Python environment first (docs/audio2face.md).'
}
if (-not (Test-Path -LiteralPath (Join-Path $site 'webengine_facial.wasm') -PathType Leaf)) {
    throw 'Build the browser facial studio first (docs/facial-studio.md).'
}
& $pythonConsole -c 'import grpc; import nvidia_ace.services.a2f_controller.v1_pb2_grpc'
if ($LASTEXITCODE -ne 0) { throw 'The Audio2Face Python dependencies are missing (docs/audio2face.md).' }
$docker = (Get-Command docker.exe -CommandType Application).Source
$existing = Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue
if ($existing -and $existing.Description -ne $description) {
    throw "Task '$name' is already owned by another application."
}
$user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
$principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited
$trigger = New-ScheduledTaskTrigger -AtLogon -User $user
$arguments = '"{0}" --site "{1}" --docker "{2}"' -f $script, $site, $docker
$action = New-ScheduledTaskAction -Execute $python -Argument $arguments -WorkingDirectory $repo
$settings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -StartWhenAvailable `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -RestartCount 2 -RestartInterval (New-TimeSpan -Minutes 1)
if ($existing -and $existing.State -in 'Running','Queued') {
    Stop-ScheduledTask -InputObject $existing
    $deadline = (Get-Date).AddSeconds(10)
    while ((Get-ScheduledTask -TaskName $name).State -in 'Running','Queued' -or
           (Get-NetTCPConnection -State Listen -LocalPort 8129,8766 -ErrorAction SilentlyContinue)) {
        if ((Get-Date) -ge $deadline) { throw 'The previous studio task did not stop.' }
        Start-Sleep -Milliseconds 200
    }
}
Register-ScheduledTask -TaskName $name -TaskPath '\' -Action $action -Trigger $trigger `
    -Principal $principal -Settings $settings -Description $description -Force | Out-Null
Start-ScheduledTask -TaskName $name -TaskPath '\'
$deadline = (Get-Date).AddSeconds(15)
do {
    try {
        $response = Invoke-WebRequest -Uri 'http://127.0.0.1:8129/' -Method Head -TimeoutSec 1 -UseBasicParsing
        if ($response.Headers['X-WebEngine-Facial-Studio'] -contains 'managed') { break }
    } catch {
        # The host may still be starting.
    }
    if ((Get-Date) -ge $deadline) {
        throw 'The task was installed but the studio did not start. Check build/facial-studio-local/studio.log.'
    }
    Start-Sleep -Milliseconds 250
} while ($true)
Write-Output 'Installed WebEngine Facial Studio for the current Windows user.'
