# One-click setup for the Red Baron static recompilation.
# Run it by double-clicking Setup.cmd in the repo folder; the README's "Getting
# Started" commands are the same thing by hand.
#
# It checks the tools, copies the CD's files into game\, lifts the game to
# C, builds build\Release\redbaron.exe (and the self-test, which it runs) and
# leaves a shortcut in this folder. Each step is skipped when its output
# already exists (-Force redoes them), so a rerun after a failure resumes.
# Everything it does goes to setup.log. Nothing of the game is downloaded: it
# comes from your copy.
#
#   -Game <path>        skip the question: the CD's .iso or a folder holding it, its
#                       drive, or a copy of its REDBARON folder (-GameDir works too)
#   -Yes                answer yes to every install question
#
# The toolkit is ..\pcrecomp, branch main (PCRECOMP_HOME overrides it). Under recomp-launcher
# (RECOMP_LAUNCHER=1) it never waits for Enter, and exit code 0 means the
# shortcut is there.
param([switch]$Force, [switch]$Yes, [Alias('GameDir')][string]$Game = "")

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Toolkit = $env:PCRECOMP_HOME
if (-not $Toolkit) { $Toolkit = Join-Path (Split-Path -Parent $Root) 'pcrecomp' }
$env:PCRECOMP_HOME = $Toolkit   # tools\lift.py and CMakeLists.txt read it
$Log = Join-Path $Root 'setup.log'
Set-Location $Root
function Log($t) { Add-Content -Path $Log -Value $t -Encoding UTF8 }
Log "==== setup $(Get-Date -Format s)"

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c; Log $t }
function Step($n, $t) { Write-Host ""; Say "[$n/5] $t" 'Cyan' }
function Pause-End { if (-not $Yes -and $env:RECOMP_LAUNCHER -ne '1') { Read-Host "Press Enter to close" | Out-Null } }
function Fail($t) {
  Say ""; Say "Setup stopped: $t" 'Red'
  Say "The details are in $Log. Fix that and run Setup.cmd again; finished steps are skipped." 'Yellow'
  Pause-End; exit 1
}
trap { Fail "$_" }
function Ask($q) { if ($Yes) { Say "$q yes"; return $true }; $a = Read-Host "$q [Y/n]"; return -not ($a -match '^[nN]') }
function Refresh-Path {
  $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}
function Have($exe) { [bool](Get-Command $exe -ErrorAction SilentlyContinue) }
# Run a program with its output in the log. Windows PowerShell turns a native
# program's stderr into errors, so 'Stop' is off while it runs.
function Exec([string[]]$cmd) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  $rest = @($cmd | Select-Object -Skip 1)
  & $cmd[0] @rest 2>&1 | ForEach-Object { Log "$_" }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  return $code
}
function Run($what, [string[]]$cmd) {
  Say "  $what..."
  $code = Exec $cmd
  if ($code -ne 0) { Fail "$what failed (exit code $code)." }
}
function Winget($name, $id, $size, [string[]]$extra = @()) {
  if (-not (Ask "  Install $name now (winget, $size)?")) { Fail "$name is required." }
  if (-not (Have winget)) { Fail "winget is missing. Install $name yourself." }
  Exec (@('winget', 'install', '-e', '--id', $id, '--accept-package-agreements', '--accept-source-agreements') + $extra) | Out-Null
  Refresh-Path
}

if ($env:RECOMP_LAUNCHER -ne '1') { Clear-Host }
Say "Red Baron: static recompilation setup" 'White'
Say "You need your own Red Baron CD (Dynamix/Sierra, DOS, the disc that also has A-10 Tank Killer) or its .iso, and about 1 GB free."

# ---------------------------------------------------------------- tools
Step 1 "Checking the tools"
# A Python that answers "Python 3.x". The Store's placeholder "python" answers
# nothing, so asking is the reliable test. The lifter needs only the stdlib.
function Find-Python {
  $user = @(Get-ChildItem "$env:LOCALAPPDATA\Programs\Python\Python3*\python.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | ForEach-Object { ,@($_.FullName) })
  foreach ($c in (@(@('py', '-3'), @('python'), @('python3')) + $user)) {
    if (-not (Have $c[0])) { continue }
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $rest = @($c | Select-Object -Skip 1)
    $v = (& $c[0] @rest --version 2>&1 | Out-String).Trim()
    $ErrorActionPreference = $old
    if ($v -match '^Python 3\.(\d+)' -and [int]$Matches[1] -ge 8) { return ,$c }
  }
  return $null
}
$pyargs = Find-Python
if (-not $pyargs) {
  Say "  Python 3 is not installed. It runs the lifter (tools\lift.py)."
  Winget 'Python 3.12' 'Python.Python.3.12' 'for your user only, about 30 MB' @('--scope', 'user')
  $pyargs = Find-Python
  if (-not $pyargs) { Fail "Python installed, but it can't be found. Install Python 3.12 from python.org yourself." }
}
Say "  Python: $($pyargs -join ' ')"

# The Visual Studio Build Tools carry a CMake of their own: use it if there is no other.
if (-not (Have cmake)) {
  $vsw = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  $i = if (Test-Path $vsw) { & $vsw -latest -products * -property installationPath }
  $c = "$i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
  if ($i -and (Test-Path "$c\cmake.exe")) { $env:Path = "$c;$env:Path" }
}
if (-not (Have cmake)) {
  Say "  CMake is not installed. It configures the build."
  Winget 'CMake' 'Kitware.CMake' 'about 35 MB'
  if (-not (Have cmake)) { Fail "CMake installed, but it is not on PATH yet. Open a new window and run Setup.cmd again." }
}

if (-not (Test-Path (Join-Path $Toolkit 'tools\lift\lift16.py'))) {
  Say "  The pcrecomp toolkit is not beside this folder ($Toolkit)."
  if (-not (Have git)) {
    Say "  git is needed to fetch it."
    Winget 'Git for Windows' 'Git.Git' 'about 60 MB'
    if (-not (Have git)) { Fail "Git did not install. Install Git for Windows yourself." }
  }
  if (-not (Ask "  Download pcrecomp now (git, about 20 MB)?")) { Fail "pcrecomp is required at $Toolkit." }
  Run "Cloning pcrecomp" @('git', 'clone', '--depth', '1', '-b', 'main', 'https://github.com/sp00nznet/pcrecomp', $Toolkit)
}
# The newest thing this game needs from it (#311).
if (-not (Select-String -Quiet -SimpleMatch 'present_pad_joystick' (Join-Path $Toolkit 'runtime\present\*.h'))) {
  Fail "your pcrecomp at $Toolkit is too old. Update it (git -C `"$Toolkit`" pull)."
}
Say "  pcrecomp: $Toolkit"

function Find-VS {
  $p = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
  if (Test-Path $p) { return (& $p -latest -version '[17.0,18.0)' -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) }
  return $null
}
if (-not (Find-VS)) {
  Say "  Visual Studio 2022 with the C++ tools is not installed. The recompiled game is C, and this is the compiler."
  Winget 'the Visual Studio 2022 Build Tools (C++)' 'Microsoft.VisualStudio.2022.BuildTools' 'about 2 GB' `
    @('--override', '--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended')
  if (-not (Find-VS)) { Fail "the Build Tools did not install. Install Visual Studio 2022 with 'Desktop development with C++' yourself." }
}
Say "  C compiler: $(Find-VS)"

# ---------------------------------------------------------------- the game
Step 2 "Copying your CD's files into game\"
if ((Test-Path 'game\PS.EXE') -and (Test-Path 'game\RB.EXE') -and (Test-Path 'game\RBMB.EXE') -and (Test-Path 'game\VOLUME.007') -and -not $Force) {
  Say "  Already there (skipping)."
} else {
  $Game = $Game.Trim('"', ' ')
  if (-not $Game -and $Yes) { Fail "No game given. Name the CD's drive or its .iso with -Game." }
  while (-not $Game) {
    $Game = (Read-Host "  Where is Red Baron? The CD's drive (D:\), its .iso, or its REDBARON folder").Trim('"', ' ')
  }
  if (-not (Test-Path $Game)) { Fail "$Game is not there." }
  # A folder holding the CD's image instead of its files.
  if ((Test-Path $Game -PathType Container) -and -not (Test-Path (Join-Path $Game 'REDBARON\PS.EXE')) -and -not (Test-Path (Join-Path $Game 'PS.EXE'))) {
    $img = Get-ChildItem $Game -Filter *.iso | Select-Object -First 1
    if (-not $img) { Fail "$Game has no REDBARON folder and no .iso. Choose the Red Baron CD or its image." }
    $Game = $img.FullName
  }
  Run "Unpacking" ($pyargs + @('tools\unpack.py', $Game))
}

# ---------------------------------------------------------------- lift
Step 3 "Recompiling the game to C"
if ((Test-Path 'work\mb\gen\recomp_dispatch.c') -and -not $Force) { Say "  Already done (skipping)." }
else { Run "Lifting" ($pyargs + @('tools\lift.py')) }

# ---------------------------------------------------------------- build
Step 4 "Building build\Release\redbaron.exe (several minutes)"
if ((Test-Path 'build\Release\redbaron.exe') -and -not $Force) { Say "  Already built (skipping)." }
else {
  Run "Configuring" @('cmake', '-B', 'build', '-G', 'Visual Studio 17 2022', '-A', 'Win32', "-DPCRECOMP_HOME=$Toolkit")
  Run "Compiling" @('cmake', '--build', 'build', '--config', 'Release', '--', '-m')
}
Run "Running the self-test" @('build\Release\selftest.exe')

# ---------------------------------------------------------------- shortcut
Step 5 "Making the shortcut"
$lnk = Join-Path $Root 'Red Baron.lnk'
$s = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk)
$s.TargetPath = Join-Path $Root 'build\Release\redbaron.exe'
$s.WorkingDirectory = $Root
$s.Save()
if (-not (Test-Path $lnk)) { Fail "the shortcut was not made." }
Say "  $lnk"
Write-Host ""
Say "Done. Double-click 'Red Baron' in this folder to play. F11 toggles fullscreen; F10 in the air is the game's own detail menu." 'Green'
Pause-End
exit 0
