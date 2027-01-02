[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$UserDataRoot,
    [Parameter(Mandatory)][string]$RuntimeReceipt,
    [Parameter(Mandatory)][string]$ContentToolReceipt,
    [string]$PythonExecutable,
    [Parameter(Mandatory)][string]$RuntimeRoot,
    [Parameter(Mandatory)][string]$GameDataRoot,
    [Parameter(Mandatory)][string]$UpdateDataRoot,
    [Parameter(Mandatory)][string]$AptToolsRoot,
    [Parameter(Mandatory)][string]$ContentToolRoot,
    [Parameter(Mandatory)][string]$RunRoot,
    [ValidateSet('30', '60', '120', '144')][int]$FrameRate,
    # Draw resolution scale (--draw_resolution_scale_x/y); 1 passes nothing (v0.1.7 behaviour).
    [ValidateSet('1', '2', '3')][int]$ResolutionScale = 1,
    [ValidateSet('none','full')][string]$ReadbackResolve,
    # controllers-all: SDL by default, so PlayStation (DualSense/DualShock), Switch and other
    # non-XInput pads work as well as Xbox pads. -InputBackend xinput keeps the old behaviour.
    [ValidateSet('xinput','sdl')][string]$InputBackend = 'sdl',
    [string]$ControllerMappingFile,
    # v0.1.7: Windowed (default) or Borderless full screen. Alt+Enter toggles while the game runs.
    [ValidateSet('Windowed','Borderless')][string]$WindowMode = 'Windowed',
    # Optional stock (unmodified) fe.big for the SBS settings menu, when the game folder's copy was modded.
    [string]$StockFeBigPath,
    [switch]$CheckOnly,
    [switch]$PrepareOnly,
    [switch]$WaitForExit,
    # sbs-preview-r1: command line for the game's RESTART TO APPLY row (written to the run folder
    # and passed as --venom_relaunch_file), and the PID of the game a restart waits for.
    [string]$RelaunchCommand,
    [int]$RelaunchAfterPid,
    # v0.1.9: update-check result file and the two command lines (check, update) for the game's
    # UPDATE row (passed as --venom_update_status_file / --venom_update_file).
    [string]$UpdateStatusFile,
    [string[]]$UpdateCommands,
    # v0.1.12-online-test: 1v1 invite test aids (used only while Online is ON).
    [switch]$OnlineInvite,
    [ValidatePattern('^[0-9A-Za-z]{16}$')][string]$OnlineJoin,
    # v0.1.12-online-test (test aid, "two installs on one PC"): start although a Venom game from ANOTHER
    # install folder is running. Each install has its own user data, caches, runs and logs; Venom
    # Online's UDP port and the game's loopback sockets move to free ports in the second process.
    [switch]$SecondInstance,
    # Test aid (user-approved): an online TEST session that accepts the live pad file (injected input).
    # Only peers started with it can join each other. Never set by the normal player path.
    [switch]$OnlineTestInput,
    # Test aid (ux-fix r39): the linked fight peer's game datagrams carry its virtual IP as the source.
    [switch]$OnlinePeerSourceVirtualIp,
    # Test aid (ux-fix r48, only with -OnlineTestInput): drive the menus from boot to the quick-match search
    # with timed pad steps: -OnlineTestRoute "<steps>", or the install folder's online-test-route.txt.
    [switch]$OnlineTestQuickMatch,
    [string]$OnlineTestRoute
)

$ErrorActionPreference = 'Stop'
$resolvedControllerMappingFile = $null
if ($PSBoundParameters.ContainsKey('ControllerMappingFile')) {
    if ([string]::IsNullOrWhiteSpace($ControllerMappingFile)) { throw 'ControllerMappingFile must name an existing absolute file path.' }
    if (![System.IO.Path]::IsPathFullyQualified($ControllerMappingFile)) { throw 'ControllerMappingFile must be an absolute file path.' }
    $mappingItem = Get-Item -LiteralPath $ControllerMappingFile -ErrorAction Stop
    if ($mappingItem -isnot [System.IO.FileInfo]) { throw 'ControllerMappingFile must name an existing file.' }
    if ($InputBackend -ne 'sdl') { throw 'ControllerMappingFile can only be used with InputBackend sdl.' }
    $resolvedControllerMappingFile = $mappingItem.FullName
}
$installedManifestPath = Join-Path $PSScriptRoot 'venom-install.json'
if (Test-Path -LiteralPath $installedManifestPath -PathType Leaf) {
    $installedManifest = Get-Content -LiteralPath $installedManifestPath -Raw | ConvertFrom-Json -AsHashtable
    if ($installedManifest.Format -ne 1) { throw 'Unsupported Venom installation manifest.' }
    $expectedLocalHash = $installedManifest.InstalledFiles['Start-Local-TU2.ps1']
    if ([string]::IsNullOrWhiteSpace($expectedLocalHash) -or (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash -ne $expectedLocalHash) {
        throw 'Installed component hash mismatch: Start-Local-TU2.ps1'
    }
}
$RuntimeRoot = (Resolve-Path -LiteralPath $RuntimeRoot).Path
$RunRoot = (Resolve-Path -LiteralPath $RunRoot).Path
$UserDataRoot = (Resolve-Path -LiteralPath $UserDataRoot).Path
$game = (Resolve-Path -LiteralPath $GameDataRoot).Path
$update = (Resolve-Path -LiteralPath $UpdateDataRoot).Path
$aptTools = (Resolve-Path -LiteralPath $AptToolsRoot).Path
if ($game -eq $update) {
    throw 'The game and title-update roots must be distinct.'
}

foreach ($writable in @($RunRoot, $UserDataRoot)) {
    foreach ($owned in @($game, $update)) {
        if ($writable -eq $owned -or $writable.StartsWith($owned.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Writable state must be outside the owned game and update trees.'
        }
    }
}
$sourceArchive = Join-Path $game 'data\xenon\fe\game\screens\createboxer\boxergrowth\boosts.big'
$builder = Join-Path $PSScriptRoot 'build-offline-xp-overlay.py'
$exe = Join-Path $RuntimeRoot 'venom_fnc_tu2_dlc.exe'
$overlayHash = 'D7EB8297F20C58E1DC9D5E5699499816E2028FA33CBA90CE39C65A544557DF9F'
$skillsHash = 'E182CA82FA728A42076081D6606581E825CE6C0BF64232B4E2BDFB7A778F2FAC'

# v0.1.7 SBS DISPLAY settings tab. Generated per run from your own stock files and served by the
# runtime's --venom_settings_ui_root redirect. The runtime redirects the Legends DLC Settings movie
# (dlc_main.big/dlc.toc of the installed Legends package); the base game's fe.big is not opened
# through the redirect, so the DISPLAY tab needs the Legends DLC, which this installer imports.
# Members-only build: no 248 MB fe.big copy per run.
$settingsBuilder = Join-Path $PSScriptRoot 'Build-SbsSettingsOverlay.py'
$stockFeBig = if ($StockFeBigPath) { (Resolve-Path -LiteralPath $StockFeBigPath).ProviderPath } else { Join-Path $game 'databigs\xenon\fe.big' }
$legendsPackage = Join-Path $UserDataRoot '0000000000000000\45410915\00000002\E40F674A98DA244CD018C51ACA9815966328CED345'
$settingsInputs = [ordered]@{
    $stockFeBig = 'F584AE369A1E9A80040161324B4DDE67F23D15F234032E17515454775A25CAD0'
    (Join-Path $legendsPackage 'dlc\data\xenon\dlc_main.big') = '4686EE204BA7AECCBAE8C5B384D76E3281EF84F10BB26F83E27DDC99DB8EAB6C'
    (Join-Path $legendsPackage 'dlc.toc') = 'D643F4E2434014CD543D979F768AC7C2BB2F4A0BEDCE1FD9E4708348339A6040'
}
$settingsOutputs = [ordered]@{
    # v0.1.9: multi-tab Settings menu: DISPLAY 200 (display + graphics rows, FPS COUNTER), CAMERA 220,
    # INPUT 230 (adds CONTROLLER LAYOUT), UPDATE 240 (UPDATE GAME press row), the key marker, plus the sbs-preview-r1 focus/exit notification wrappers.
    # v0.1.12-online-test: plus the ONLINE tab (category 300) and the GYM tabs (Venom Online M4/M5);
    # ux-fix: ONLINE row 307 INVITE A FRIEND (1V1), JOIN WITH CODE labels for 1v1 codes, RESOLUTION
    # label "1X (LOCKED: ONLINE IS ON)";
    # v0.1.13 (normal release): UPDATE GAME reads UP TO DATE (V0.1.13) again (the test build showed
    # TEST BUILD (V0.1.12) - NO UPDATES).
    # v0.1.16: UPDATE GAME labels UP TO DATE, PREPARING UPDATE..., RESTART TO UPDATE - PRESS A (in-game update).
    # v0.1.20: INPUT tab adds TRIGGER EFFECTS (DUALSENSE) and TRIGGER EFFECT STRENGTH (rows 235/236).
    # v0.1.21: DISPLAY tab adds 3D MODE (RESTART) DEPTH MAP / TRUE STEREO (row 208).
    # GYM tab: SKILL POINT LIMIT (row 330).
    # LEGACY tab (category 340): BAREKNUCKLE FIGHTS (row 341).
    # EXTRAS tab (category 350, rows 351-356) and the CAMERA adjustments (rows 224-229).
    'base\gamesettingdata.big'    = '317188F806BD8FD70F1702E52D63A7C637EAAFFC8B44D52A7062FECD52E84578'
    # sbs-preview-r1: press-start screen with VENOM under the logo (served by the runtime redirect).
    'base\03_pressstart.big'      = '68D6618A791CD6DC41AE4F2596EF131272AA8E3674B405EDDAC05A6384D0DAB6'
    'legends\gamesettingdata.big' = '8F522231652ECC6E6359778578D3BA7DB0D5ECE9EBA1BCF5CA66DFBA85B2A38D'
    'legends\dlc_main.big'        = '06A71835F08000E1B926330E9B4BF3F89FAFA8DD2E173E22CC05CAA3765E51E9'
    'legends\dlc.toc'             = 'B53D3606CCAFA9BD16008833426E395D5B7C0E420BB48D12A06629F2BAA77BAC'
}
# v0.1.9: PlayStation / keyboard button pictures (INPUT > BUTTON PICTURES). Generated into
# <settings-ui>\prompts from your own stock glyph movies when that setting is not Xbox; the runtime
# reads them there (venom_button_prompts_root default). The keyboard key caps follow keyboard.txt.
# Pins: digest of the sorted 'style/name.big sha256' lines of each style (keyboard: default map only).
$promptsBuilder = Join-Path $PSScriptRoot 'Build-ButtonPrompts.py'
# v0.1.21: true stereo frame script (DISPLAY > 3D MODE). Pins: your stock chunklzx file and the generated script.
$stereoBuilder = Join-Path $PSScriptRoot 'Build-TrueStereoScrape.py'
$stockScrapeHash = '0D06355EACECA533E029496C3B33CC1C4A640B2930D1EBFE4C145F2D19C57EF1'
$stereoScrapeHash = 'E4D5EFCDFAB5B6B3835984B592441940832935609639C5C53885A9566CCF4BE2'
$promptsPins = @{
    playstation = 'F3F5C6AED04C62F1B075A92930EF2962E387BF2B44754611331C8BB905ABF373'
    keyboard    = '544C99533CE2C927AFFFF803ACE0BE2646A118D82158E68BEA73E7E1BF58BC6C'
}
function Test-SbsSettingsInputs {
    foreach ($item in $settingsInputs.GetEnumerator()) {
        if (!(Test-Path -LiteralPath $item.Key -PathType Leaf)) { return "missing $($item.Key)" }
        if ((Get-FileHash -LiteralPath $item.Key -Algorithm SHA256).Hash -ne $item.Value) { return "not the stock file: $($item.Key)" }
    }
    return $null
}

$ContentToolRoot = (Resolve-Path -LiteralPath $ContentToolRoot).Path
$contentTool = Join-Path $ContentToolRoot 'fnc_content.exe'
$speechRoot = Join-Path $game 'datadlc\dlc_pack1\dlc\data\xenon\loc\eng\speech'
$speechFiles = @(
    @{ Name='speech_eng_dlc_samples.sbr'; Source='13EE8BF8835B9F6F11D6B9A4599D094BDB4452DA3002DF2471574D747F276D6E'; Decoded='08B7BB2C4AA798669AAA14F0976CEA4A0DC7F7871D886DFDCB5DB382E6DA4A2B' },
    @{ Name='speech_eng_dlc_samples.sbs'; Source='71C9602D5982F47F2095DA6DE1BFF276E30739A6430A1EAD78066D918B172DD2'; Decoded='68F0609AA77D7C20234FE601774C2AB2E660C05CC7BE0531947A37E4D1EAA654' }
)

$build = Get-Content -LiteralPath $RuntimeReceipt -Raw | ConvertFrom-Json -AsHashtable
$helper = Get-Content -LiteralPath $ContentToolReceipt -Raw | ConvertFrom-Json -AsHashtable
if ($build.compiledObjects.Count -ne 219 -or
    $build.inputs.retailXex -ne '90a698c71aa714e383ce092750ce767e07145f1ca38d8a9c9b3bd8005ea29ff6' -or
    $build.inputs.tu2Xexp -ne '8429d60620012112285809e6b6545af646056b9fccba3d1b88bb71c32ea9a8ae') {
    throw 'The title build receipt does not bind all219objects to the exact retail/TU2 inputs.'
}
if ((Resolve-Path -LiteralPath $helper.ToolRoot).ProviderPath -ne $ContentToolRoot) {
    throw 'Content helper receipt root differs from ContentToolRoot.'
}
$expected = [ordered]@{
    $contentTool = $helper.ToolFiles['fnc_content.exe']
    (Join-Path $ContentToolRoot 'rexruntimerd.dll') = $helper.ToolFiles['rexruntimerd.dll']
    (Join-Path $ContentToolRoot 'TracyClientrd.dll') = $helper.ToolFiles['TracyClientrd.dll']
    $exe = $build.titleSha256
    (Join-Path $RuntimeRoot 'rexruntimerd.dll') = $build.runtimeFiles['rexruntimerd.dll']
    (Join-Path $RuntimeRoot 'rexgpu-xenosrd.dll') = $build.runtimeFiles['rexgpu-xenosrd.dll']
    (Join-Path $RuntimeRoot 'TracyClientrd.dll') = $build.runtimeFiles['TracyClientrd.dll']
    (Join-Path $game 'data\xenon\shaders\adaptfixedshader.fxo') = '95975518EAAA000E6148A5A59141627A3A48631BB8B98BAE5617DE6CD5A41109'
    (Join-Path $game 'default.xex') = '90A698C71AA714E383CE092750CE767E07145F1CA38D8A9C9B3BD8005EA29FF6'
    (Join-Path $update 'default.xexp') = '8429D60620012112285809E6B6545AF646056B9FCCBA3D1B88BB71C32EA9A8AE'
    $sourceArchive = '2A464FADCF5E4A07DE5A0EBA2C16892B47656BACF96856B01323023057443330'
}

$siblingPatch = Join-Path $game 'default.xexp'
if (Test-Path -LiteralPath $siblingPatch) {
    if (!(Test-Path -LiteralPath $siblingPatch -PathType Leaf)) { throw 'The optional game-root title update is not a file.' }
    $expected[$siblingPatch] = '8429D60620012112285809E6B6545AF646056B9FCCBA3D1B88BB71C32EA9A8AE'
}

foreach ($asset in $speechFiles) {
    $expected[(Join-Path $speechRoot $asset.Name)] = $asset.Source
}
foreach ($item in $expected.GetEnumerator()) {
    if ($item.Value -notmatch '^[a-fA-F0-9]{64}$') { throw "Missing or invalid input hash: $($item.Key)" }
    if (!(Test-Path -LiteralPath $item.Key -PathType Leaf)) {
        throw "Missing exact TU2 input: $($item.Key)"
    }
    if ((Get-FileHash -LiteralPath $item.Key -Algorithm SHA256).Hash -ne $item.Value) {
        throw "Unexpected hash for exact TU2 input: $($item.Key)"
    }
}
foreach ($tool in @($builder, $settingsBuilder, (Join-Path $aptTools 'aptpatch_display.py'), (Join-Path $aptTools 'refpack_enc.py'), (Join-Path $aptTools 'refpack.py'), (Join-Path $aptTools 'ebbig.py'), (Join-Path $aptTools 'aptdis.py'))) {
    if (!(Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw "Missing XP archive build input: $tool"
    }
}
if ($PythonExecutable) { $python = (Resolve-Path -LiteralPath $PythonExecutable).ProviderPath }
else { $python = (Get-Command python.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source }

function Copy-ControllerMappingFileToRun {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$SourcePath,
        [Parameter(Mandatory)][string]$RunRoot
    )
    $destination = Join-Path $RunRoot 'gamecontrollerdb.txt'
    Copy-Item -LiteralPath $SourcePath -Destination $destination
    if (!(Test-Path -LiteralPath $destination -PathType Leaf)) { throw 'The private SDL mapping copy was not created.' }
    return $destination
}
# v0.1.12-online-test: the ONLINE tab's next-start switch, saved by the game in venom-settings.
function Test-VenomOnlineOn {
    $file = Join-Path $UserDataRoot 'venom-settings'
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { return $false }
    $on = $false
    foreach ($line in Get-Content -LiteralPath $file) {
        if ($line -match '^\s*venom_online=(true|false)\s*$') { $on = $Matches[1] -eq 'true' }
    }
    return $on
}
# The SDK build receipt of this install (<output>\sdk\sdk-build-receipt.json next to <output>\title).
function Get-VenomSdkReceipt {
    $candidate = Join-Path (Split-Path -Parent (Split-Path -Parent $RuntimeReceipt)) 'sdk\sdk-build-receipt.json'
    if (Test-Path -LiteralPath $candidate -PathType Leaf) { return (Resolve-Path -LiteralPath $candidate).ProviderPath }
    return $null
}
function New-TU2LaunchArgumentList {
    [CmdletBinding()]
    param(
        [Parameter(Mandatory)][string]$GameRoot,
        [Parameter(Mandatory)][string]$UpdateRoot,
        [Parameter(Mandatory)][string]$UserDataRoot,
        [Parameter(Mandatory)][string]$RunRoot,
        [Parameter(Mandatory)][string]$XpRoot,
        [Parameter(Mandatory)][string]$SpeechRoot,
        [Parameter(Mandatory)][ValidateSet('xinput','sdl')][string]$InputBackend,
        [string]$ControllerMappingFile,
        [int]$FrameRate,
        [int]$ResolutionScale = 1,
        [string]$ReadbackResolve,
        [string]$SettingsUiRoot,
        [ValidateSet('Windowed','Borderless')][string]$WindowMode = 'Windowed',
        [string]$RelaunchFile,
        [string]$UpdateStatusFile,
        [string]$UpdateFile,
        [string]$VenomVersion
    )
    $arguments = @(
        "--game_data_root=$GameRoot",
        "--update_data_root=$UpdateRoot",
        "--user_data_root=$UserDataRoot",
        "--storage_root=$RunRoot",
        "--log_file=$RunRoot\runtime.log",
        "--venom_offline_xp_ui_root=$XpRoot",
        "--venom_legends_speech_root=$SpeechRoot",
        '--venom_tu2_recover_823ddfe0=true',
        '--gpu_allow_invalid_fetch_constants=true',
        '--log_level=info',
        '--gpu_plugin=xenos',
        '--mount_cache=true',
        "--fullscreen=$(($WindowMode -eq 'Borderless').ToString().ToLowerInvariant())",
        '--vsync=false',
        '--license_mask=4294967295',
        '--fnc_dlc_unlock=true',
        '--fnc_skip_intro=true',
        '--render_target_path_d3d12=rtv',
        '--host_present_from_non_ui_thread=false',
        "--input_backend=$InputBackend",
        '--mnk_mode=true',
        '--venom_writable_guest_cache=true',
        '--allow_game_relative_writes=false',
        # v0.1.7: in-game SBS 3D settings (DISPLAY tab, venom-sbs-profile in the user data) and the
        # presenter hold that keeps the last frame instead of a black flash on brief inactive frames.
        '--venom_native_sbs_settings=true',
        '--venom_hold_guest_output_on_inactive=true'
    )
    if ($SettingsUiRoot) {
        if (![System.IO.Path]::IsPathFullyQualified($SettingsUiRoot)) { throw 'The settings overlay path must be absolute.' }
        $arguments += "--venom_settings_ui_root=$SettingsUiRoot"
    }
    if ($ControllerMappingFile) {
        if (![System.IO.Path]::IsPathFullyQualified($ControllerMappingFile)) { throw 'The staged SDL mapping path must be absolute.' }
        $arguments += "--hid_mappings_file=$ControllerMappingFile"
    }
    if ($FrameRate) { $arguments += "--fnc_frame_rate=$FrameRate" }
    # fps-resolution-r2: draw resolution scale (the SBS depth path supports 2x/3x).
    # ux-fix: Venom Online runs at 1x (a launch-only setting, Venom Online design 3.1). The player's
    # own scale stays in venom-display-settings and applies again once Online is off.
    if ($ResolutionScale -gt 1 -and !(Test-VenomOnlineOn)) {
        $arguments += "--draw_resolution_scale_x=$ResolutionScale", "--draw_resolution_scale_y=$ResolutionScale"
    }
    if ($ReadbackResolve) { $arguments += "--readback_resolve=$ReadbackResolve" }
    if ($RelaunchFile) { $arguments += "--venom_relaunch_file=$RelaunchFile" }
    if ($UpdateStatusFile) { $arguments += "--venom_update_status_file=$UpdateStatusFile" }
    if ($UpdateFile) { $arguments += "--venom_update_file=$UpdateFile" }
    # v0.1.27: the window title shows the installed version.
    if ($VenomVersion -match '^v\d+(\.\d+)+$') { $arguments += "--venom_version=$VenomVersion" }
    # v0.1.9: CAMERA and INPUT rows (camera, keyboard mode, button pictures, vibration, controller layout and bindings), saved by the game in
    # venom-settings (flag=value). Only these flags and plain values are passed back.
    $savedSettings = Join-Path $UserDataRoot 'venom-settings'
    if (Test-Path -LiteralPath $savedSettings -PathType Leaf) {
        $allowed = @(
            'venom_camera_mode','venom_camera_first_person',
            'venom_camera_cycle_button','venom_keyboard','venom_button_prompts','venom_vibration',
            'venom_controller_layout','venom_pad_a','venom_pad_b','venom_pad_x','venom_pad_y',
            'venom_pad_lb','venom_pad_rb','venom_pad_lt','venom_pad_rt','venom_pad_l3','venom_pad_r3',
            # v0.1.20: DualSense adaptive triggers (on/off, strength 0..100).
            'venom_trigger_haptics','venom_trigger_strength',
            # v0.1.21: DISPLAY > 3D MODE = TRUE STEREO (next start; the frame script is generated below).
            'venom_true_stereo')
        foreach ($line in Get-Content -LiteralPath $savedSettings) {
            # EXTRAS > TEXTURE MEMORY: how much graphics memory unused textures may keep (soft/hard limit, MB).
            if ($line -match '^\s*venom_extra_texture_memory=([12])\s*$') {
                $limits = @{ '1' = @(1536, 2560); '2' = @(4096, 6144) }[$Matches[1]]
                $arguments += "--texture_cache_memory_limit_soft=$($limits[0])", "--texture_cache_memory_limit_hard=$($limits[1])"
            }
            if ($line -match '^\s*(venom_[a-z0-9_]+)=(true|false|-?[0-9]{1,3})\s*$' -and $allowed -contains $Matches[1]) {
                $arguments += "--$($Matches[1])=$($Matches[2])"
            }
        }
    }
    # v0.1.12-online-test (Venom Online design 3.1): the ONLINE tab's switch applies at the next start.
    # The game writes venom_online=true to venom-settings only after the first-time notice is accepted;
    # the launcher then starts the game online (the runtime never persists the flag itself). Off, the
    # default, passes nothing and every online call behaves as in v0.1.11.
    if (Test-VenomOnlineOn) {
        $arguments += '--venom_online=true'
        # The simulation identity reads the title and SDK build receipts (code and GPU plugin parts).
        $arguments += "--venom_online_build_receipt=$((Resolve-Path -LiteralPath $RuntimeReceipt).ProviderPath)"
        $sdkReceipt = Get-VenomSdkReceipt
        if ($sdkReceipt) { $arguments += "--venom_online_sdk_receipt=$sdkReceipt" }
        if ($OnlineInvite) { $arguments += '--venom_online_invite_open=true' }
        if ($OnlineTestInput) {
            $arguments += '--venom_online_test_input=true'
            Write-Output 'ONLINE TEST INPUT ON - test sessions only (injected pad input allowed; only other test sessions can join).'
        }
        if ($OnlineJoin) { $arguments += "--venom_online_invite_join=$($OnlineJoin.ToUpperInvariant())" }
        if ($OnlinePeerSourceVirtualIp) { $arguments += '--venom_online_peer_source=1' }
        # ux-fix r48 (test aid): timed pad steps from boot to the quick-match search.
        if ($OnlineTestQuickMatch) {
            if (!$OnlineTestInput) {
                Write-Warning '-OnlineTestQuickMatch needs -OnlineTestInput; ignored.'
            } else {
                $route = $OnlineTestRoute
                $routeFile = Join-Path (Split-Path -Parent $PSScriptRoot) 'online-test-route.txt'
                if ([string]::IsNullOrWhiteSpace($route) -and (Test-Path -LiteralPath $routeFile -PathType Leaf)) {
                    $route = ((Get-Content -LiteralPath $routeFile) | Where-Object { $_ -notmatch '^\s*#' }) -join ' '
                }
                $route = ($route -replace '[^0-9A-Za-z ,;]', ' ').Trim()
                if ([string]::IsNullOrWhiteSpace($route)) {
                    Write-Warning "-OnlineTestQuickMatch: no route (give -OnlineTestRoute or fill $routeFile); menus are not driven."
                } else {
                    $arguments += "--venom_online_test_route=$route"
                    Write-Output "ONLINE TEST QUICK MATCH route: $route"
                }
            }
        }
    } elseif ($OnlineInvite -or $OnlineJoin) {
        Write-Warning 'Online is OFF: -OnlineInvite / -OnlineJoin are ignored. Turn it on in Settings > ONLINE and start again.'
    }
    return $arguments
}
if ($CheckOnly) {
    Write-Output 'Exact TU2 launch inputs verified. The XP and Legends speech overlays are generated on launch.'
    if (Test-VenomOnlineOn) { Write-Output 'Venom Online: ON (the game starts online at resolution scale 1x; turn it off in Settings > ONLINE, applies at the next start).' }
    else { Write-Output 'Venom Online: OFF (turn it on in Settings > ONLINE; applies at the next start).' }
    $settingsProblem = Test-SbsSettingsInputs
    if ($settingsProblem) { Write-Output "SBS DISPLAY settings tab: not available ($settingsProblem)." }
    else { Write-Output 'SBS DISPLAY settings tab: stock inputs verified; the overlay is generated on launch.' }
    return
}

function Initialize-TU2RunAssets {
    $run = Join-Path $RunRoot ('tu2-native-launch-' + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff') + '-' + $PID)
    $overlay = Join-Path $run 'offline-xp'
    New-Item -ItemType Directory -Path $overlay, "$run\cache\replay", "$run\cache\replay_metadata", "$run\cache\replay\1\1" | Out-Null
    $patchedArchive = Join-Path $overlay 'boosts.big'
    & $python -B $builder $aptTools $sourceArchive $patchedArchive | Out-Host
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $patchedArchive -PathType Leaf)) {
        throw 'The offline XP archive could not be generated.'
    }
    if ((Get-FileHash -LiteralPath $patchedArchive -Algorithm SHA256).Hash -ne $overlayHash) {
        throw 'Generated offline XP archive differs from the verified native test.'
    }
    # Legacy Mode: RESET SKILL POINTS on the Skills screen. Without this file the game shows its own screen.
    $skillsSource = Join-Path (Split-Path -Parent $sourceArchive) 'offensivedefensive.big'
    $skillsArchive = Join-Path $overlay 'offensivedefensive.big'
    if (Test-Path -LiteralPath $skillsSource -PathType Leaf) {
        & $python -B $builder $aptTools $skillsSource $skillsArchive --skills | Out-Host
    }
    if (!(Test-Path -LiteralPath $skillsArchive -PathType Leaf) -or
        (Get-FileHash -LiteralPath $skillsArchive -Algorithm SHA256).Hash -ne $skillsHash) {
        if (Test-Path -LiteralPath $skillsArchive) { Remove-Item -LiteralPath $skillsArchive }
        Write-Warning 'Reset Skill Points is not available: the Skills screen could not be prepared.'
    }

    $speechOverlay = Join-Path $run 'legends-speech'
    New-Item -ItemType Directory -Path $speechOverlay | Out-Null
    foreach ($asset in $speechFiles) {
        $inputPath = Join-Path $speechRoot $asset.Name
        $outputPath = Join-Path $speechOverlay $asset.Name
        & $contentTool unlzx $inputPath $outputPath | Out-Host
        if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $outputPath -PathType Leaf)) {
            throw "The Legends commentary file could not be decoded: $($asset.Name)"
        }
        if ((Get-FileHash -LiteralPath $outputPath -Algorithm SHA256).Hash -ne $asset.Decoded) {
            throw "Decoded commentary differs from the verified runtime asset: $($asset.Name)"
        }
    }

    $settingsRoot = $null
    $settingsProblem = Test-SbsSettingsInputs
    if ($settingsProblem) {
        Write-Host "SBS DISPLAY settings tab skipped: $settingsProblem"
    } else {
        $settingsRoot = Join-Path $run 'settings-ui'
        $settingsArgs = @('-I', '-B', $settingsBuilder, '--apt-tools', $aptTools, '--stock-fe', $stockFeBig,
            '--stock-dlc-main', (Join-Path $legendsPackage 'dlc\data\xenon\dlc_main.big'),
            '--stock-dlc-toc', (Join-Path $legendsPackage 'dlc.toc'), '--out', $settingsRoot, '--members-only')
        & $python @settingsArgs | Out-Host
        if ($LASTEXITCODE -ne 0) { throw 'The SBS settings overlay could not be generated.' }
        foreach ($item in $settingsOutputs.GetEnumerator()) {
            $path = Join-Path $settingsRoot $item.Key
            if (!(Test-Path -LiteralPath $path -PathType Leaf) -or (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $item.Value) {
                throw "Generated SBS settings overlay differs from the verified build: $($item.Key)"
            }
        }
    }

    # v0.1.9: button pictures for INPUT > BUTTON PICTURES = PLAYSTATION / KEYBOARD (restart to apply).
    $promptsStyle = 0
    $savedSettingsFile = Join-Path $UserDataRoot 'venom-settings'
    if (Test-Path -LiteralPath $savedSettingsFile -PathType Leaf) {
        foreach ($line in Get-Content -LiteralPath $savedSettingsFile) {
            if ($line -match '^\s*venom_button_prompts=([0-2])\s*$') { $promptsStyle = [int]$Matches[1] }
        }
    }
    if ($promptsStyle -gt 0) {
        $promptArt = Join-Path $game 'data\xenon\fe\external\ion_sports07\platform\proxy\art'
        $promptsProblem = $null
        if (!$settingsRoot) { $promptsProblem = 'the Settings menu files were not generated' }
        elseif (!(Test-Path -LiteralPath $promptArt -PathType Container)) { $promptsProblem = "missing $promptArt" }
        elseif (!(Test-Path -LiteralPath $promptsBuilder -PathType Leaf) -or !(Test-Path -LiteralPath (Join-Path $PSScriptRoot 'xenos_dxt.py') -PathType Leaf)) { $promptsProblem = 'the button picture builder is missing' }
        else {
            $promptsRoot = Join-Path $settingsRoot 'prompts'
            $promptArgs = @('-I', '-B', $promptsBuilder, '--apt-tools', $aptTools, '--art', $promptArt, '--out', $promptsRoot, '--no-preview')
            $keyboardFile = Join-Path $UserDataRoot 'keyboard.txt'
            if (Test-Path -LiteralPath $keyboardFile -PathType Leaf) { $promptArgs += @('--keyboard', $keyboardFile) }
            & $python @promptArgs | Out-Host
            $promptsReceipt = Join-Path $promptsRoot 'button-prompts.json'
            if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $promptsReceipt -PathType Leaf)) { $promptsProblem = 'the button pictures could not be generated' }
            else {
                $receipt = Get-Content -LiteralPath $promptsReceipt -Raw | ConvertFrom-Json -AsHashtable
                foreach ($style in @('playstation', 'keyboard')) {
                    if ($style -eq 'keyboard' -and !$receipt.KeyboardMapIsDefault) { continue }
                    [string[]]$keys = @($receipt.Outputs.Keys | Where-Object { $_.StartsWith("$style/") })
                    [Array]::Sort($keys, [StringComparer]::Ordinal)
                    $lines = ($keys | ForEach-Object { "$_ $($receipt.Outputs[$_].Sha256)`n" }) -join ''
                    $digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($lines)))
                    if ($keys.Count -ne 44 -or $digest -ne $promptsPins[$style]) { $promptsProblem = "the $style pictures differ from the verified build" }
                }
                foreach ($style in @('playstation', 'keyboard')) {
                    foreach ($item in $receipt.Outputs.GetEnumerator()) {
                        if (!$item.Key.StartsWith("$style/")) { continue }
                        $file = Join-Path $promptsRoot $item.Key
                        if (!(Test-Path -LiteralPath $file -PathType Leaf) -or (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $item.Value.Sha256) {
                            $promptsProblem = "generated file differs from its receipt: $($item.Key)"
                        }
                    }
                }
            }
            if ($promptsProblem) { Remove-Item -LiteralPath $promptsRoot -Recurse -Force -ErrorAction SilentlyContinue }
        }
        if ($promptsProblem) { Write-Host "Button pictures skipped: $promptsProblem. The game shows Xbox buttons." }
        else { Write-Host "Button pictures: $(@('', 'PlayStation', 'keyboard')[$promptsStyle]) (generated from your stock files)." }
    }
    # v0.1.21: DISPLAY > 3D MODE = TRUE STEREO. While SIDE-BY-SIDE 3D is on, the in-fight frame script
    # is generated from your own fnbgame.scrape (decoded, then edited to draw each eye into its own
    # half of the frame) into <settings-ui>\stereo; the runtime serves it in place of the stock one.
    # Any problem leaves the stock script (depth-based SBS in fights).
    $trueStereo = $false
    if (Test-Path -LiteralPath $savedSettingsFile -PathType Leaf) {
        foreach ($line in Get-Content -LiteralPath $savedSettingsFile) {
            if ($line -match '^\s*venom_true_stereo=true\s*$') { $trueStereo = $true }
        }
    }
    if ($trueStereo) {
        $sbsProfile = Join-Path $UserDataRoot 'venom-sbs-profile'
        $sbsOn = (Test-Path -LiteralPath $sbsProfile -PathType Leaf) -and (@(Get-Content -LiteralPath $sbsProfile))[1] -eq 'on'
        $stockScrape = Join-Path $game 'data\xenon\scrape\fnbgame.scrape'
        $stereoProblem = $null
        if (!$sbsOn) { $stereoProblem = 'SIDE-BY-SIDE 3D is off' }
        elseif (!$settingsRoot) { $stereoProblem = 'the Settings menu files were not generated' }
        elseif (!(Test-Path -LiteralPath $stereoBuilder -PathType Leaf)) { $stereoProblem = 'the true stereo builder is missing' }
        elseif (!(Test-Path -LiteralPath $stockScrape -PathType Leaf) -or (Get-FileHash -LiteralPath $stockScrape -Algorithm SHA256).Hash -ne $stockScrapeHash) { $stereoProblem = 'your fnbgame.scrape is not the expected TU2 file' }
        else {
            $decoded = Join-Path $run 'fnbgame-stock.scrape'
            & $contentTool unlzx $stockScrape $decoded | Out-Host
            $stereoOut = Join-Path $settingsRoot 'stereo\fnbgame.scrape'
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $stereoOut) | Out-Null
            if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $decoded -PathType Leaf)) { $stereoProblem = 'fnbgame.scrape could not be decoded' }
            else {
                & $python -I -B $stereoBuilder $decoded $stereoOut | Out-Host
                if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $stereoOut -PathType Leaf) -or (Get-FileHash -LiteralPath $stereoOut -Algorithm SHA256).Hash -ne $stereoScrapeHash) {
                    $stereoProblem = 'the true stereo frame script differs from the verified build'
                    Remove-Item -LiteralPath $stereoOut -Force -ErrorAction SilentlyContinue
                }
            }
        }
        if ($stereoProblem) { Write-Host "True stereo skipped: $stereoProblem. Fights use depth-based SBS." }
        else { Write-Host 'True stereo: fights draw one view per eye (frame script generated from your stock files).' }
    }
    $mappingCopy = $null
    if ($resolvedControllerMappingFile) {
        $mappingCopy = Copy-ControllerMappingFileToRun -SourcePath $resolvedControllerMappingFile -RunRoot $run
    }
    [pscustomobject]@{
        Run = $run
        XpRoot = $overlay
        SpeechRoot = $speechOverlay
        SettingsUiRoot = $settingsRoot
        ControllerMappingFile = $mappingCopy
    }
}

if ($PrepareOnly) {
    if ($WaitForExit) { throw 'PrepareOnly does not launch a game process.' }
    Initialize-TU2RunAssets
    return
}

# sbs-preview-r1: a RESTART TO APPLY relaunch first waits for the previous game to end.
if ($RelaunchAfterPid) {
    $previous = Get-Process -Id $RelaunchAfterPid -ErrorAction SilentlyContinue
    if ($previous) {
        Write-Output "Restart: waiting for game PID $RelaunchAfterPid to end."
        if (!$previous.WaitForExit(120000)) { throw "The previous game process (PID $RelaunchAfterPid) did not end." }
    }
    Write-Output "Restart: previous game ended; launching again."
}
$launchLock = [System.Threading.Mutex]::new($false, 'Local\FightNightChampionVenom-TU2-Launch')
$locked = $false
try {
    try {
        $locked = $launchLock.WaitOne($(if ($RelaunchAfterPid) { 30000 } else { 0 }))
    } catch [System.Threading.AbandonedMutexException] {
        $locked = $true
    }
    if (!$locked) { throw 'A native launch is already in progress.' }
    # -SecondInstance: other installs' game processes are allowed; one from this install is not.
    $runtimeFolder = [IO.Path]::GetFullPath($RuntimeRoot).TrimEnd('\') + '\'
    function Get-OtherGameProcess {
        $all = @(Get-Process -Name 'venom*','xenia*','rexglue*' -ErrorAction SilentlyContinue |
            Where-Object { $_.ProcessName -ne 'VenomInstaller' -and $_.Id -ne $PID })
        if (!$SecondInstance) { return $all }
        $same = @($all | Where-Object { $_.Path -and ([IO.Path]::GetFullPath($_.Path)).StartsWith($runtimeFolder, [StringComparison]::OrdinalIgnoreCase) })
        $unknown = @($all | Where-Object { !$_.Path })
        return @($same) + @($unknown)
    }
    $old = @(Get-OtherGameProcess)
    if ($SecondInstance) {
        $others = @(Get-Process -Name 'venom*' -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -ne 'VenomInstaller' -and $old.Id -notcontains $_.Id })
        if ($others.Count) { Write-Output "Second instance: another install's game is running (PID $($others.Id -join ', ')); starting this one too." }
        # Two installs with one Venom Online identity cannot invite or match each other (a save
        # upgrade carries identity.key from the previous install, by design).
        $myId = Join-Path $UserDataRoot 'venom-online\identity.pub'
        foreach ($o in $others) {
            if (!$o.Path) { continue }
            $otherId = Join-Path (Split-Path -Parent (Split-Path -Parent $o.Path)) 'user-data\venom-online\identity.pub'
            if ((Test-Path -LiteralPath $myId -PathType Leaf) -and (Test-Path -LiteralPath $otherId -PathType Leaf) -and
                ((Get-Content -LiteralPath $myId -Raw).Trim() -eq (Get-Content -LiteralPath $otherId -Raw).Trim())) {
                throw ("-SecondInstance: this install has the same Venom Online identity as the running game (PID $($o.Id)). " +
                       "For a two-install test, move this install's user-data\venom-online\identity.* and installation.* away; a new identity is made at the next start.")
            }
        }
    }
    # v0.1.9: a RESTART TO APPLY / update relaunch waits (up to 2 minutes) for any other game
    # process to close instead of failing at once.
    if ($old.Count -and $RelaunchAfterPid) {
        Write-Output "Restart: waiting for other game process(es) to close (PID $($old.Id -join ', '))."
        $deadline = [DateTime]::UtcNow.AddSeconds(120)
        while ($old.Count -and [DateTime]::UtcNow -lt $deadline) {
            Start-Sleep -Seconds 2
            $old = @(Get-OtherGameProcess)
        }
    }
    if ($old.Count) {
        if ($SecondInstance) { throw "-SecondInstance: a Venom game from this same install is running (PID $($old.Id -join ', ')). Use a second install folder for the second game." }
        throw "Close the previous game process before launching TU2 (PID $($old.Id -join ', '))."
    }

    if ((Test-VenomOnlineOn) -and $ResolutionScale -gt 1) {
        Write-Output "Venom Online is ON: resolution scale 1x for this start (your saved ${ResolutionScale}x applies again when Online is off)."
    }
    $prepared = Initialize-TU2RunAssets
    $run = $prepared.Run
    $overlay = $prepared.XpRoot
    $speechOverlay = $prepared.SpeechRoot
    $relaunchFile = $null
    if ($RelaunchCommand) {
        $relaunchFile = Join-Path $run 'venom-relaunch.txt'
        [IO.File]::WriteAllText($relaunchFile, $RelaunchCommand + "`n", [Text.UTF8Encoding]::new($false))
    }
    $updateFile = $null
    if ($UpdateCommands -and $UpdateCommands.Count -eq 2) {
        $updateFile = Join-Path $run 'venom-update.txt'
        [IO.File]::WriteAllText($updateFile, ($UpdateCommands -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
    }

    $releaseFile = Join-Path $PSScriptRoot 'venom-release.json'
    $venomVersion = if (Test-Path -LiteralPath $releaseFile -PathType Leaf) {
        try { [string](Get-Content -LiteralPath $releaseFile -Raw | ConvertFrom-Json).version } catch { '' }
    } else { '' }

    $psi = [System.Diagnostics.ProcessStartInfo]::new($exe)
    $psi.UseShellExecute = $false
    $psi.WorkingDirectory = $run
    $arguments = New-TU2LaunchArgumentList `
        -GameRoot $game `
        -UpdateRoot $update `
        -UserDataRoot $UserDataRoot `
        -RunRoot $run `
        -XpRoot $overlay `
        -SpeechRoot $speechOverlay `
        -InputBackend $InputBackend `
        -ControllerMappingFile $prepared.ControllerMappingFile `
        -FrameRate $FrameRate `
        -ResolutionScale $ResolutionScale `
        -ReadbackResolve $ReadbackResolve `
        -SettingsUiRoot $prepared.SettingsUiRoot `
        -WindowMode $WindowMode `
        -RelaunchFile $relaunchFile `
        -UpdateStatusFile $UpdateStatusFile `
        -UpdateFile $updateFile `
        -VenomVersion $venomVersion
    foreach ($argument in $arguments) { $psi.ArgumentList.Add($argument) }

    $process = [System.Diagnostics.Process]::Start($psi)
    Write-Output "Started native TU2 PID $($process.Id)"
    Write-Output "Log: $run\runtime.log"
    if ($process.WaitForExit(5000)) {
        throw "Native TU2 stopped during startup with exit code $($process.ExitCode)."
    }
    if ($WaitForExit) {
        $process.WaitForExit()
        # 75 = RESTART TO APPLY: the game started a relaunch before it ended.
        if ($process.ExitCode -eq 75) { Write-Output 'Native TU2 ended for a restart (exit code 75).' }
        elseif ($process.ExitCode -eq 76) { Write-Output 'Native TU2 ended for an update (exit code 76).' }
        elseif ($process.ExitCode -ne 0) { throw "Native TU2 exited with code $($process.ExitCode)." }
    }
} finally {
    if ($locked) { $launchLock.ReleaseMutex() }
    $launchLock.Dispose()
}








