# Start Microsoft's own Visual Studio 2022 Build Tools installer with the components Venom needs:
#   MSVC v143 x64/x86 build tools (14.44.35207 on Visual Studio 2022 17.14) and Windows 11 SDK 10.0.26100.
# The bootstrapper is downloaded from Microsoft only and must carry a valid Microsoft Authenticode
# signature before it runs. Microsoft's installer opens normally: you review it, accept its license
# and approve its administrator prompt yourself. Nothing is installed silently.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Install-BuildTools.ps1
#   -Directory <folder>  where the bootstrapper is saved (default: %TEMP%\venom-build-tools)
#   -DownloadOnly        download and check the signature, print the command, do not run it
param([string]$Directory, [switch]$DownloadOnly)
$ErrorActionPreference = 'Stop'
$url = 'https://aka.ms/vs/17/release/vs_buildtools.exe'
# The same component set as the Build Tools instance that produced the pinned toolchain (no
# workload "recommended" extras such as ASAN, which add files to the MSVC lib folder).
$components = @(
    'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
    'Microsoft.VisualStudio.Component.Windows11SDK.26100'
)
$installPath = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\2022\BuildTools-Venom'
if (!$Directory) { $Directory = Join-Path $env:TEMP 'venom-build-tools' }
[IO.Directory]::CreateDirectory($Directory) | Out-Null
$exe = Join-Path $Directory 'vs_buildtools.exe'
Write-Output "Downloading Microsoft's Build Tools installer from $url ..."
$ProgressPreference = 'SilentlyContinue'
Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $exe
$signature = Get-AuthenticodeSignature -LiteralPath $exe
$subject = if ($signature.SignerCertificate) { $signature.SignerCertificate.Subject } else { '' }
if ($signature.Status -ne 'Valid' -or $subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)') {
    throw "The downloaded file is not validly signed by Microsoft ($($signature.Status); $subject). It was not run."
}
Write-Output "Signature: valid, $subject"
$arguments = @('--installPath', "`"$installPath`"")
foreach ($component in $components) { $arguments += @('--add', $component) }
$arguments += '--wait'
Write-Output ("Command: `"$exe`" " + ($arguments -join ' '))
if ($DownloadOnly) { exit 0 }
Write-Output "Starting Microsoft's installer. Review it, then click Install there; Venom continues when it closes."
$process = Start-Process -FilePath $exe -ArgumentList $arguments -Wait -PassThru
Write-Output "Microsoft's installer exited with code $($process.ExitCode)."
if ($process.ExitCode -eq 3010) { Write-Output 'Windows asks for a restart to finish; Venom setup can usually continue now.' }
exit $(if ($process.ExitCode -eq 3010) { 0 } else { $process.ExitCode })
