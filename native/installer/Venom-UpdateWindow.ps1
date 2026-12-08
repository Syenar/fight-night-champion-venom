# v0.1.15: the "Venom update" progress window shown while the game's UPDATE GAME row updates Venom.
# venom_maintenance.py starts it (Windows PowerShell, no console) and writes the progress to a small JSON
# file; this window only reads that file. At the end: if the update was quick the game starts again by
# itself (the window says so and closes); otherwise an OPEN GAME button starts it when the player wants.
#   powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File Venom-UpdateWindow.ps1 -ProgressFile <json>
# -SnapshotFile (tests only): also save a picture of the window after each change of state.
param([Parameter(Mandatory)][string]$ProgressFile, [string]$SnapshotFile)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

function Read-Progress {
    try { return Get-Content -LiteralPath $ProgressFile -Raw -Encoding UTF8 | ConvertFrom-Json } catch { return $null }
}
function Set-Bar([int]$value) {
    # Visual styles animate the fill; stepping past the value and back shows it at once.
    $value = [math]::Min(100, [math]::Max(0, $value))
    $bar.Maximum = 101
    $bar.Value = $value + 1
    $bar.Value = $value
    $bar.Maximum = 100
    $bar.Refresh()
}
function Save-Snapshot([string]$name) {
    if (!$SnapshotFile) { return }
    $bmp = New-Object System.Drawing.Bitmap $form.Width, $form.Height
    $form.DrawToBitmap($bmp, (New-Object System.Drawing.Rectangle 0, 0, $form.Width, $form.Height))
    $bmp.Save(($SnapshotFile -replace '\.png$', '') + "-$name.png"); $bmp.Dispose()
}
function Format-Elapsed([double]$seconds) {
    $t = [TimeSpan]::FromSeconds([math]::Max(0, [math]::Floor($seconds)))
    if ($t.TotalHours -ge 1) { return '{0}:{1:mm}:{1:ss}' -f [int][math]::Floor($t.TotalHours), $t }
    return '{0}:{1:ss}' -f [int][math]::Floor($t.TotalMinutes), $t
}

$font = New-Object System.Drawing.Font('Segoe UI', 10)
$form = New-Object System.Windows.Forms.Form
$form.Text = 'Venom update'
$form.ClientSize = New-Object System.Drawing.Size(520, 236)
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false
$form.StartPosition = 'CenterScreen'
$form.TopMost = $true
$form.Font = $font
$form.BackColor = [System.Drawing.Color]::FromArgb(24, 24, 28)
$form.ForeColor = [System.Drawing.Color]::White

$title = New-Object System.Windows.Forms.Label
$title.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 14)
$title.SetBounds(20, 16, 480, 30)
$title.Text = 'Updating Fight Night Champion Venom'
$step = New-Object System.Windows.Forms.Label
$step.SetBounds(20, 54, 480, 22)
$step.Text = 'Starting...'
$bar = New-Object System.Windows.Forms.ProgressBar
$bar.SetBounds(20, 82, 480, 22)
$bar.Minimum = 0; $bar.Maximum = 100
$detail = New-Object System.Windows.Forms.Label
$detail.SetBounds(20, 110, 480, 40)
$detail.ForeColor = [System.Drawing.Color]::FromArgb(170, 170, 178)
$detail.Font = New-Object System.Drawing.Font('Segoe UI', 9)
$elapsed = New-Object System.Windows.Forms.Label
$elapsed.SetBounds(20, 152, 480, 20)
$elapsed.ForeColor = [System.Drawing.Color]::FromArgb(170, 170, 178)
$elapsed.Font = New-Object System.Drawing.Font('Segoe UI', 9)

function New-Button([string]$text, [int]$x) {
    $b = New-Object System.Windows.Forms.Button
    $b.Text = $text
    $b.SetBounds($x, 186, 130, 34)
    $b.FlatStyle = 'Flat'
    $b.BackColor = [System.Drawing.Color]::FromArgb(48, 48, 56)
    $b.ForeColor = [System.Drawing.Color]::White
    $b.Visible = $false
    return $b
}
$open = New-Button 'OPEN GAME' 230
$open.BackColor = [System.Drawing.Color]::FromArgb(176, 24, 32)
$close = New-Button 'CLOSE' 370
$form.Controls.AddRange(@($title, $step, $bar, $detail, $elapsed, $open, $close))

$script:finishedAt = $null
$script:gameSeenAt = $null
$script:state = $null

$open.Add_Click({
    $p = Read-Progress
    if ($p -and $p.launcher -and (Test-Path -LiteralPath $p.launcher)) {
        $shell = if ($p.shell -and (Test-Path -LiteralPath $p.shell)) { $p.shell } else { 'powershell.exe' }
        Start-Process -FilePath $shell -WindowStyle Hidden -WorkingDirectory (Split-Path -Parent (Split-Path -Parent $p.launcher)) `
            -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $p.launcher + '"')) | Out-Null
        $open.Enabled = $false
        $step.Text = 'Starting the game...'
        $script:state = 'opening'
        $script:finishedAt = Get-Date
    }
})
$close.Add_Click({ $form.Close() })

$timer = New-Object System.Windows.Forms.Timer
$timer.Interval = 500
$timer.Add_Tick({
    $p = Read-Progress
    if (-not $p) { return }
    if ($p.from -and $p.to) { $title.Text = "Updating Venom $($p.from) to $($p.to)" }
    $started = try { [DateTime]::Parse($p.startedUtc).ToUniversalTime() } catch { [DateTime]::UtcNow }
    $endUtc = if ($p.finishedUtc) { try { [DateTime]::Parse($p.finishedUtc).ToUniversalTime() } catch { [DateTime]::UtcNow } } else { [DateTime]::UtcNow }
    if ($script:state -eq 'opening' -or $script:state -eq 'autostart') {
        # Close once the game is running (or after 2 minutes).
        if (Get-Process -Name 'venom_fnc_tu2_dlc' -ErrorAction SilentlyContinue) {
            if (-not $script:gameSeenAt) { $script:gameSeenAt = Get-Date }
            if (((Get-Date) - $script:gameSeenAt).TotalSeconds -ge 3) { $form.Close() }
        } elseif (((Get-Date) - $script:finishedAt).TotalSeconds -ge 120) { $form.Close() }
        return
    }
    if ($p.state -eq 'running') {
        $step.Text = [string]$p.step
        $detail.Text = [string]$p.detail
        if ([double]$p.percent -lt 0) { $bar.Style = 'Marquee' } else { $bar.Style = 'Continuous'; Set-Bar ([int][double]$p.percent) }
        $elapsed.Text = 'Elapsed ' + (Format-Elapsed ($endUtc - $started).TotalSeconds) + $(if ($p.estimate) { '   (' + $p.estimate + ')' } else { '' })
        Save-Snapshot 'running'
        return
    }
    $bar.Style = 'Continuous'
    $elapsed.Text = 'Took ' + (Format-Elapsed ($endUtc - $started).TotalSeconds)
    if ($p.state -eq 'done') {
        Set-Bar 100
        $title.Text = "Venom $($p.to) is installed"
        $detail.Text = 'Your saves and settings were kept.'
        $script:finishedAt = Get-Date
        if ($p.autostart) {
            $step.Text = 'Starting the game again...'
            $script:state = 'autostart'
        } else {
            $step.Text = 'The update is finished.'
            $open.Visible = $true; $close.Visible = $true
            $form.AcceptButton = $open
            $script:state = 'done'
            $timer.Interval = 1000
        }
        $form.Activate()
    } elseif ($p.state -eq 'failed') {
        $title.Text = 'The update did not finish'
        $step.Text = 'Your previous version was kept; the game starts as before.'
        $detail.Text = [string]$p.detail
        Set-Bar 0
        $close.Left = 370; $close.Visible = $true
        $script:state = 'failed'
        $form.Activate()
    }
    if ($script:state -in @('done', 'failed')) { $timer.Stop() }
    if ($script:state) { Save-Snapshot $script:state }
})
$form.Add_Shown({ $timer.Start(); $form.Activate() })
[void]$form.ShowDialog()
