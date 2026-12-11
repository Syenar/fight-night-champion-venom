[CmdletBinding()]
param(
    # Frame rate and draw resolution scale. Passing either saves it to venom-display-settings in
    # the user data (the in-game DISPLAY menu writes the same file); later launches reuse it.
    # Without a saved file: 60 fps, 1x (v0.1.7 behaviour).
    [ValidateSet(30,60,120,144)][int]$FrameRate,
    [ValidateSet(1,2,3)][int]$ResolutionScale,
    [ValidateSet('none','full')][string]$ReadbackResolve,
    [ValidateSet('xinput','sdl')][string]$InputBackend,
    [string]$ControllerMappingFile,
    [ValidateSet('Windowed','Borderless')][string]$WindowMode,
    [string]$StockFeBigPath,
    [switch]$CheckOnly,
    [switch]$PrepareOnly,
    [switch]$WaitForExit,
    # sbs-preview-r1: set by the game's RESTART TO APPLY row. Wait for that game process to end,
    # then launch again (the saved display settings supply the new resolution scale).
    [int]$RelaunchAfterPid,
    # v0.1.9 maintenance. -Verify prints a report of every release file (RESULT: ALL MATCH or what
    # differs); -Repair restores/rebuilds what differs; -CheckForUpdate asks GitHub for a newer
    # release; -Update downloads, verifies and installs it in place (saves and settings are kept).
    [switch]$Verify,
    [switch]$Repair,
    [switch]$CheckForUpdate,
    [switch]$Update,
    # Set by the game's UPDATE row: wait for that game process to end, update, start again.
    [int]$UpdateAfterPid,
    # v0.1.15: internal. The game's UPDATE row starts this launcher in a console; it starts itself again
    # with this switch and no window, and the update shows the "Venom update" progress window instead.
    [switch]$UpdateHidden,
    # v0.1.16: internal. The game's UPDATE GAME row runs this (no window) while the game keeps running: download,
    # verify and prepare the newer release. It is installed at the next start (RESTART TO UPDATE).
    [switch]$StageUpdate,
    # Skip the background update check at start-up (also: environment VENOM_UPDATE_CHECK=0).
    [switch]$NoUpdateCheck,
    # v0.1.12-online-test (Venom Online test aids). -OnlineIdentity prints this install's online build
    # fingerprint and exits (starts nothing). With Online ON (Settings > ONLINE): -OnlineInvite opens a
    # private 1v1 invite at start (code in <user data>\venom-online\invite-code.txt); -OnlineJoin <code>
    # joins one.
    [switch]$OnlineIdentity,
    [switch]$OnlineInvite,
    [ValidatePattern('^[0-9A-Za-z]{16}$')][string]$OnlineJoin,
    # Test aid ("two installs on one PC"): start while a Venom game from another install folder runs.
    [switch]$SecondInstance,
    # Test aid (user-approved): online TEST session that accepts the live pad file (see Start-Local).
    [switch]$OnlineTestInput,
    # Test aid (ux-fix r39): the linked fight peer's game datagrams carry its virtual IP as the source.
    [switch]$OnlinePeerSourceVirtualIp,
    # Test aid (ux-fix r48, only with -OnlineTestInput): drive the menus from boot to the quick-match search
    # with timed pad steps: -OnlineTestRoute "<steps>", or the install folder's online-test-route.txt.
    [switch]$OnlineTestQuickMatch,
    [string]$OnlineTestRoute
)
$ErrorActionPreference = 'Stop'
$config = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'venom-install.json') -Raw | ConvertFrom-Json -AsHashtable
if ($config.Format -ne 1) { throw 'Unsupported Venom installation manifest.' }

# v0.1.9: verify / repair / update run before the component checks below, so a damaged
# installation can still be reported and repaired.
$venomPython = $config.Paths['PythonExecutable']
$maintenanceScript = Join-Path $PSScriptRoot 'venom_maintenance.py'
$updaterScript = Join-Path $PSScriptRoot 'venom_updater.py'
# v0.1.9: a relaunch (RESTART TO APPLY or after an update) runs without a console the player
# watches, so a failure is also shown in a message box.
function Show-VenomMessage([string]$Text) {
    try {
        Add-Type -Namespace VenomUi -Name Box -MemberDefinition '[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int MessageBoxW(System.IntPtr h, string text, string caption, uint type);' -ErrorAction SilentlyContinue
        [void][VenomUi.Box]::MessageBoxW([IntPtr]::Zero, $Text, 'Fight Night Champion Venom', 0x00040030)  # OK | warning | topmost
    } catch { Write-Warning $Text }
}
$updateStatusFile = Join-Path $config.Paths['RunRoot'] 'venom-update-status.txt'
$shell = (Get-Process -Id $PID).Path
if ($StageUpdate) {
    if (!$venomPython -or !(Test-Path -LiteralPath $venomPython -PathType Leaf)) { throw "The installation's Python is missing: $venomPython" }
    Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
    $log = Join-Path $config.Paths['RunRoot'] ('stage-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff') + '-' + $PID + '.log')
    & $venomPython -B $updaterScript stage --install $PSScriptRoot --status-file $updateStatusFile 2>&1 |
        ForEach-Object { "$_" } | Out-File -LiteralPath $log -Encoding utf8
    exit $LASTEXITCODE
}
if ($Verify -or $Repair -or $CheckForUpdate -or $Update -or $PSBoundParameters.ContainsKey('UpdateAfterPid')) {
    if (!$venomPython -or !(Test-Path -LiteralPath $venomPython -PathType Leaf)) { throw "The installation's Python is missing: $venomPython" }
    # Never run from inside the launcher folder: an update replaces it.
    Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
    if ($Verify -or $Repair) {
        & $venomPython -B $maintenanceScript $(if ($Repair) { 'repair' } else { 'verify' }) --install $PSScriptRoot
        exit $LASTEXITCODE
    }
    if ($CheckForUpdate) {
        & $venomPython -B $updaterScript check --install $PSScriptRoot --status-file $updateStatusFile
        exit $LASTEXITCODE
    }
    if ($PSBoundParameters.ContainsKey('UpdateAfterPid') -and !$UpdateHidden) {
        # v0.1.15: no console for the player: run the update again without a window (progress window instead).
        $env:VENOM_UPDATE_UI = '1'
        $hiddenArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'), '-UpdateHidden')
        foreach ($entry in $PSBoundParameters.GetEnumerator()) {
            if ($entry.Value -is [System.Management.Automation.SwitchParameter]) {
                if ($entry.Value.IsPresent) { $hiddenArgs += "-$($entry.Key)" }
            } else { $hiddenArgs += "-$($entry.Key)", ('"' + [string]$entry.Value + '"') }
        }
        Start-Process -FilePath $shell -ArgumentList $hiddenArgs -WindowStyle Hidden -WorkingDirectory (Get-Location).Path | Out-Null
        exit 0
    }
    if ($UpdateHidden) { $env:VENOM_UPDATE_UI = '1' }
    $log = Join-Path $config.Paths['RunRoot'] ('update-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff') + '-' + $PID + '.log')
    Start-Transcript -LiteralPath $log | Out-Null
    $code = 1
    try {
        $updateArgs = @('-B', $updaterScript, 'update', '--install', $PSScriptRoot, '--status-file', $updateStatusFile)
        if ($PSBoundParameters.ContainsKey('UpdateAfterPid')) { $updateArgs += '--after-pid', $UpdateAfterPid }
        # Through the pipeline so the transcript (runs/update-*.log) records the updater output too.
        & $venomPython @updateArgs 2>&1 | ForEach-Object { "$_" } | Out-Host
        $code = $LASTEXITCODE
        if ($code -eq 0 -or $code -eq 3) { Write-Output 'Venom update: finished.' }
        else {
            Write-Warning "Venom update did not complete (exit code $code). Details: $log"
            if ($UpdateHidden) {
                # The progress window reports failures of the install step; earlier ones (no connection,
                # download) are shown here, since there is no console.
                $progress = Join-Path $config.Paths['RunRoot'] 'venom-update-progress.json'
                $shown = (Test-Path -LiteralPath $progress) -and ((Get-Item -LiteralPath $progress).LastWriteTimeUtc -gt (Get-Date).ToUniversalTime().AddMinutes(-2)) -and
                    ((Get-Content -LiteralPath $progress -Raw) -match '"state": "failed"')
                if (!$shown) { Show-VenomMessage "The update did not finish (exit code $code). Your previous version was kept.`n`nDetails: $log" }
            }
        }
        if ($PSBoundParameters.ContainsKey('UpdateAfterPid')) {
            if ($code -ne 0 -and $code -ne 3) { Start-Sleep -Seconds 10 }
            # Start the game again with the launcher now in this folder (new after a successful update).
            $again = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + (Join-Path $PSScriptRoot 'Start-Installed-TU2.ps1') + '"'))
            foreach ($name in @('ReadbackResolve','InputBackend','ControllerMappingFile','WindowMode','StockFeBigPath')) {
                if ($PSBoundParameters.ContainsKey($name)) { $again += "-$name", ('"' + [string]$PSBoundParameters[$name] + '"') }
            }
            # v0.1.9: relaunch mode, so the start waits for a closing game instead of failing.
            if ($PSBoundParameters.ContainsKey('UpdateAfterPid')) { $again += '-RelaunchAfterPid', [string]$UpdateAfterPid }
            Write-Output 'Starting the game again.'
            # Output to a file, not a pipe: the game inherits the handles and would keep a pipe open.
            $relaunchLog = "$log.relaunch.txt"
            $starter = Start-Process -FilePath $shell -ArgumentList $again -NoNewWindow -PassThru `
                -RedirectStandardOutput $relaunchLog -RedirectStandardError "$relaunchLog.err"
            $starter.WaitForExit()
            Get-Content -LiteralPath $relaunchLog, "$relaunchLog.err" -ErrorAction SilentlyContinue | Out-Host
            if ($starter.ExitCode -ne 0) {
                Write-Warning "The game could not be started again (exit code $($starter.ExitCode)); start it with Start-Installed-TU2.ps1."
                Show-VenomMessage ("The game could not be started again after the update (exit code $($starter.ExitCode)).`n`n" +
                    "Start it again with Start-Installed-TU2.ps1.`n`nDetails: $relaunchLog")
            }
        }
    } finally {
        Stop-Transcript | Out-Null
    }
    exit $code
}
# v0.1.16: install a release the game's UPDATE GAME row prepared, before the game starts (RESTART TO UPDATE,
# or the next normal start). The "Venom update" window shows the progress; saves and settings are kept.
$installOutput = Split-Path -Parent $PSScriptRoot
$pendingRecord = Join-Path (Split-Path -Parent $installOutput) ('.venom-update\' + (Split-Path -Leaf $installOutput) + '\pending.json')
if (!$CheckOnly -and !$PrepareOnly -and !$OnlineIdentity -and $env:VENOM_UPDATE_APPLY -ne '0' -and
    (Test-Path -LiteralPath $pendingRecord -PathType Leaf) -and $venomPython -and (Test-Path -LiteralPath $venomPython -PathType Leaf)) {
    $releaseFile = Join-Path $PSScriptRoot 'venom-release.json'
    $before = (Get-Content -LiteralPath $releaseFile -Raw | ConvertFrom-Json).version
    $startDir = (Get-Location).Path
    Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
    $log = Join-Path $config.Paths['RunRoot'] ('update-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff') + '-' + $PID + '.log')
    $env:VENOM_UPDATE_UI = '1'
    Start-Transcript -LiteralPath $log | Out-Null
    try {
        $applyArgs = @('-B', $updaterScript, 'apply', '--install', $PSScriptRoot, '--status-file', $updateStatusFile)
        if ($PSBoundParameters.ContainsKey('RelaunchAfterPid')) { $applyArgs += '--after-pid', $RelaunchAfterPid }
        & $venomPython @applyArgs 2>&1 | ForEach-Object { "$_" } | Out-Host
        $applyCode = $LASTEXITCODE
    } finally {
        Stop-Transcript | Out-Null
        Remove-Item Env:VENOM_UPDATE_UI -ErrorAction SilentlyContinue
    }
    $after = try { (Get-Content -LiteralPath $releaseFile -Raw | ConvertFrom-Json).version } catch { $before }
    if ($after -ne $before) {
        # Updated: after a long update the window offers OPEN GAME; otherwise start the new launcher now.
        $noAutostart = Join-Path $config.Paths['RunRoot'] 'venom-update-no-autostart.txt'
        if (Test-Path -LiteralPath $noAutostart -PathType Leaf) {
            $fresh = (Get-Item -LiteralPath $noAutostart).LastWriteTimeUtc -gt [DateTime]::UtcNow.AddMinutes(-10)
            Remove-Item -LiteralPath $noAutostart -Force -ErrorAction SilentlyContinue
            if ($fresh) { Write-Output "Venom $after is installed; the game is started from the update window (OPEN GAME)."; exit 0 }
        }
        Write-Output "Venom $after is installed; starting the game."
        $again = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath)
        foreach ($entry in $PSBoundParameters.GetEnumerator()) {
            if ($entry.Key -eq 'RelaunchAfterPid') { continue }  # that game has closed
            if ($entry.Value -is [System.Management.Automation.SwitchParameter]) {
                if ($entry.Value.IsPresent) { $again += "-$($entry.Key)" }
            } else { $again += "-$($entry.Key)", [string]$entry.Value }
        }
        Set-Location -LiteralPath $startDir
        & $shell @again
        exit $LASTEXITCODE
    }
    if ($applyCode -ne 0) { Write-Warning "The prepared update was not installed (exit code $applyCode); starting $before. Details: $log" }
    Set-Location -LiteralPath $startDir
}
$installedLauncherHash = $config.InstalledFiles['Start-Installed-TU2.ps1']
if ([string]::IsNullOrWhiteSpace($installedLauncherHash) -or (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash -ne $installedLauncherHash) {
    throw 'Installed component hash mismatch: Start-Installed-TU2.ps1'
}
foreach ($name in @('Start-Local-TU2.ps1','build-offline-xp-overlay.py','Build-SbsSettingsOverlay.py','Build-ButtonPrompts.py','Build-TrueStereoScrape.py','xenos_dxt.py','Owned-Dlc.ps1','owned-dlc-manifest.json','venom_maintenance.py','venom_updater.py','save_upgrade.py','venom-release.json')) {
    if ((Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $name)).Hash -ne $config.InstalledFiles[$name]) {
        throw "Installed component hash mismatch: $name"
    }
}
$paths = @{}
foreach ($name in @('RuntimeRoot','GameDataRoot','UpdateDataRoot','AptToolsRoot','ContentToolRoot','RunRoot','UserDataRoot','RuntimeReceipt','ContentToolReceipt','PythonExecutable')) {
    if (!$config.Paths[$name]) { throw "Missing installed path: $name" }
    $paths[$name] = $config.Paths[$name]
}
foreach ($name in @('RuntimeReceipt','ContentToolReceipt')) {
    $pin = $config.InstalledReceiptHashes[$name]
    if ($pin -notmatch '^[a-fA-F0-9]{64}$' -or (Get-FileHash -LiteralPath $paths[$name] -Algorithm SHA256).Hash -ne $pin) {
        throw "Installed receipt hash mismatch: $name"
    }
}
# v0.1.12-online-test: the online build fingerprint. Two PCs can fight only with equal code hashes
# (the game also compares the game data, TU2, DLC and fight settings when the PCs connect).
if ($OnlineIdentity) {
    $title = Get-Content -LiteralPath $paths['RuntimeReceipt'] -Raw | ConvertFrom-Json -AsHashtable
    $sdkReceiptPath = Join-Path (Split-Path -Parent (Split-Path -Parent $paths['RuntimeReceipt'])) 'sdk\sdk-build-receipt.json'
    $sdk = if (Test-Path -LiteralPath $sdkReceiptPath -PathType Leaf) { Get-Content -LiteralPath $sdkReceiptPath -Raw | ConvertFrom-Json -AsHashtable } else { @{} }
    $release = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'venom-release.json') -Raw | ConvertFrom-Json -AsHashtable
    $code = [string]$title['simulationObjectCodeSha256']
    $tool = [string]$title['toolchainIdentity']
    $lock = [string]$sdk['patchLockSha256']
    $text = "venom-online-build-fingerprint/v1`n$code`n$tool`n$lock`n"
    $fingerprint = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($text))).ToLowerInvariant()
    Write-Output "Venom $($release['version']) online build fingerprint: $($fingerprint.Substring(0, 16))"
    Write-Output "  simulation code hash : $code"
    Write-Output "  toolchain identity   : $tool"
    Write-Output "  SDK patch lock       : $lock"
    foreach ($name in @('venom_fnc_tu2_dlc.exe','rexruntimerd.dll','rexgpu-xenosrd.dll')) {
        $file = Join-Path $paths['RuntimeRoot'] $name
        if (Test-Path -LiteralPath $file -PathType Leaf) { Write-Output ("  {0,-21}: {1}" -f $name, (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()) }
    }
    if (!$code -or !$tool) { Write-Output '  This install was not built with --online: online fights are not possible.' }
    $settingsFile = Join-Path $paths['UserDataRoot'] 'venom-settings'
    $on = (Test-Path -LiteralPath $settingsFile -PathType Leaf) -and (@(Get-Content -LiteralPath $settingsFile) -match '^\s*venom_online=true\s*$').Count -gt 0
    Write-Output "  Online switch        : $(if ($on) { 'ON' } else { 'OFF' })"
    exit 0
}
. (Join-Path $PSScriptRoot 'Owned-Dlc.ps1')
$dlcItems=Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'owned-dlc-manifest.json') | ConvertFrom-Json
$localDlc=Join-Path $paths.UserDataRoot '0000000000000000\45410915'
Assert-VenomOwnedDlc -TitleRoot $localDlc -Files $dlcItems
$launchOptions = @{
    FrameRate = 60
    ResolutionScale = 1
    ReadbackResolve = 'full'
}
# Saved display settings: "VENOM_DISPLAY_1`n<frame rate>`n<scale>`n" (LF), shared with the title.
$displayPath = Join-Path $paths.UserDataRoot 'venom-display-settings'
if (Test-Path -LiteralPath $displayPath -PathType Leaf) {
    $saved = @((Get-Content -LiteralPath $displayPath -Raw) -split "`r?`n")
    if ($saved.Count -ge 3 -and $saved[0] -eq 'VENOM_DISPLAY_1' -and
        @('30','60','120','144') -contains $saved[1] -and @('1','2','3') -contains $saved[2]) {
        $launchOptions.FrameRate = [int]$saved[1]
        $launchOptions.ResolutionScale = [int]$saved[2]
    } else {
        Write-Warning "Ignoring unreadable display settings: $displayPath"
    }
}
if ($PSBoundParameters.ContainsKey('FrameRate') -or $PSBoundParameters.ContainsKey('ResolutionScale')) {
    if ($PSBoundParameters.ContainsKey('FrameRate')) { $launchOptions.FrameRate = $FrameRate }
    if ($PSBoundParameters.ContainsKey('ResolutionScale')) { $launchOptions.ResolutionScale = $ResolutionScale }
    if (!$CheckOnly) {
        $text = "VENOM_DISPLAY_1`n$($launchOptions.FrameRate)`n$($launchOptions.ResolutionScale)`n"
        $temp = "$displayPath.tmp"
        [IO.File]::WriteAllText($temp, $text, [Text.UTF8Encoding]::new($false))
        Move-Item -LiteralPath $temp -Destination $displayPath -Force
    }
}
Write-Output "Display: $($launchOptions.FrameRate) fps, resolution scale $($launchOptions.ResolutionScale)x"
foreach ($name in @('ReadbackResolve','InputBackend','ControllerMappingFile','WindowMode','StockFeBigPath','CheckOnly','PrepareOnly','WaitForExit','OnlineInvite','OnlineJoin','SecondInstance','OnlineTestInput','OnlinePeerSourceVirtualIp','OnlineTestQuickMatch','OnlineTestRoute')) {
    if ($PSBoundParameters.ContainsKey($name)) {
        $launchOptions[$name] = $PSBoundParameters[$name]
    }
}
# sbs-preview-r1: command line the game runs for RESTART TO APPLY (it appends -RelaunchAfterPid).
# Frame rate and scale are not forwarded: the relaunch reads them from venom-display-settings.
$relaunch = @('"' + $shell + '"', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $PSCommandPath + '"'))
foreach ($name in @('ReadbackResolve','InputBackend','ControllerMappingFile','WindowMode','StockFeBigPath')) {
    if ($PSBoundParameters.ContainsKey($name)) {
        $value = [string]$PSBoundParameters[$name]
        if ($value.Contains('"')) { throw "Unsupported quote character in -$name." }
        $relaunch += "-$name", ('"' + $value + '"')
    }
}
# ux-fix: the restart (RESTART TO APPLY, RESTART NOW, hold-to-restart, UPDATE GAME) keeps -NoUpdateCheck.
if ($NoUpdateCheck) { $relaunch += '-NoUpdateCheck' }
# The restart of a second instance stays a second instance.
if ($SecondInstance) { $relaunch += '-SecondInstance' }
if ($OnlineTestInput) { $relaunch += '-OnlineTestInput' }
if ($OnlinePeerSourceVirtualIp) { $relaunch += '-OnlinePeerSourceVirtualIp' }
$launchOptions.RelaunchCommand = $relaunch -join ' '
# v0.1.9: the game's UPDATE row runs line 1 (check) and then line 2 + " -UpdateAfterPid <pid>".
if (!$CheckOnly -and !$PrepareOnly) {
    $checkCommand = ('"' + $venomPython + '"'), '-B', ('"' + $updaterScript + '"'), 'check', '--install',
        ('"' + $PSScriptRoot + '"'), '--status-file', ('"' + $updateStatusFile + '"')
    $launchOptions.UpdateStatusFile = $updateStatusFile
    $launchOptions.UpdateCommands = @(($checkCommand -join ' '), $launchOptions.RelaunchCommand)
    # Background check at most every 6 hours (the game shows the result; it never blocks start-up).
    $stale = $true
    if (Test-Path -LiteralPath $updateStatusFile -PathType Leaf) {
        $age = [DateTime]::UtcNow - (Get-Item -LiteralPath $updateStatusFile).LastWriteTimeUtc
        $lines = @((Get-Content -LiteralPath $updateStatusFile -Raw) -split "`n")
        $stale = $age.TotalHours -ge 6 -or $lines.Count -lt 2 -or @('up_to_date','available') -notcontains $lines[1]
    }
    if ($NoUpdateCheck -or $env:VENOM_UPDATE_CHECK -eq '0') {
        Write-Output 'Update check: skipped.'
    } elseif ($stale -and $venomPython -and (Test-Path -LiteralPath $venomPython -PathType Leaf)) {
        Start-Process -FilePath $venomPython -WindowStyle Hidden -WorkingDirectory (Split-Path -Parent $PSScriptRoot) -ArgumentList @(
            '-B', ('"' + $updaterScript + '"'), 'check', '--install', ('"' + $PSScriptRoot + '"'),
            '--status-file', ('"' + $updateStatusFile + '"')) | Out-Null
        Write-Output 'Update check: started in the background.'
    } else {
        Write-Output "Update check: last result kept ($updateStatusFile)."
    }
}
if ($PSBoundParameters.ContainsKey('RelaunchAfterPid')) {
    # v0.1.15: after a long update the "Venom update" window offers OPEN GAME instead of starting the game.
    $noAutostart = Join-Path $paths.RunRoot 'venom-update-no-autostart.txt'
    if (Test-Path -LiteralPath $noAutostart -PathType Leaf) {
        $fresh = (Get-Item -LiteralPath $noAutostart).LastWriteTimeUtc -gt [DateTime]::UtcNow.AddMinutes(-10)
        Remove-Item -LiteralPath $noAutostart -Force -ErrorAction SilentlyContinue
        if ($fresh) { Write-Output 'Update finished; the game is started from the update window (OPEN GAME).'; exit 0 }
    }
    $launchOptions.RelaunchAfterPid = $RelaunchAfterPid
    $transcript = Join-Path $paths.RunRoot ('relaunch-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff') + '-' + $PID + '.log')
    Start-Transcript -LiteralPath $transcript | Out-Null
}
try {
    & (Join-Path $PSScriptRoot 'Start-Local-TU2.ps1') @paths @launchOptions
} catch {
    if ($PSBoundParameters.ContainsKey('RelaunchAfterPid')) {
        Show-VenomMessage ("The game could not be started again.`n`n$($_.Exception.Message)`n`n" +
            "Close any other Fight Night Champion Venom window and start the game with Start-Installed-TU2.ps1.`n`nDetails: $transcript")
    }
    throw
} finally {
    if ($PSBoundParameters.ContainsKey('RelaunchAfterPid')) { Stop-Transcript | Out-Null }
}

