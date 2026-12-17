# Build the native S60 application. Run on the SDK drive.
param(
    [Parameter(Mandatory=$true)][string]$Sdk,
    [switch]$PatchOnly,
    [Security.SecureString]$Passphrase,
    [Parameter(Mandatory=$true)][string]$Certificate,
    [Parameter(Mandatory=$true)][string]$Key
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path
$base = (Resolve-Path $Sdk).Path.TrimEnd('\')
if ($root.Substring(0,2) -ne $base.Substring(0,2)) {throw 'Use the same drive for the SDK and the project.'}
$epoc = Join-Path $base 'epoc32'
$certificatePath = (Resolve-Path $Certificate).Path
$keyPath = (Resolve-Path $Key).Path
$oldPath = $env:PATH
$oldRoot = $env:EPOCROOT
Push-Location $root
try {
    $env:EPOCROOT = $base.Substring(2) + '\'
    $env:PATH = "$epoc\tools;$epoc\gcc\bin;$oldPath"
    New-Item -ItemType Directory -Force build,Internal\oeds | Out-Null
    & python tools\build_ds_tables.py
    if ($LASTEXITCODE) {throw 'Failed to prepare DS tables.'}
    if ($PatchOnly) {
        $stem = 'OEDS-Patch-1.0.2'
        $manifest = 'oeds_patch.pkg'
    } else {
        $stem = 'OEDS'
        $manifest = 'oeds.pkg'
        Copy-Item gamedata\orcsandelves.bar,gamedata\orcsandelves.mod,gamedata\rom.nds Internal\oeds
        foreach ($file in 'sound.zip','russian.zip') {
            if (!(Test-Path -LiteralPath "Internal\oeds\$file")) {throw "Prepare $file first (see SYMBIAN.md)."}
        }
        & "$PSScriptRoot\build_icon.ps1"
    }
    Set-Location "$root\group"
    & cmd.exe /d /c 'call bldmake bldfiles && call abld build gcce urel > ..\build\symbian.log 2>&1'
    # Some ABLD versions report success on a failed compile. Check the log too.
    if ($LASTEXITCODE -ne 0 -or (Select-String -Quiet -Path ..\build\symbian.log -Pattern 'error:|error [0-9]|undefined reference|fatal error|make.*\*\*\*|cannot find')) {
        Get-Content ..\build\symbian.log -Tail 30
        throw 'GCCE failed. See build\symbian.log.'
    }
    Set-Location "$root\sis"
    Copy-Item "$epoc\release\gcce\urel\oeds.exe" -Destination .
    if (!$PatchOnly) {
        Copy-Item "$epoc\data\oeds.rsc","$epoc\data\oeds_reg.rsc",..\build\oeds.mif,..\build\oeds.mbm -Destination .
    }
    & makesis $manifest "$stem.sis"
    if ($LASTEXITCODE -ne 0) {throw 'MakeSIS failed'}
    if (!$Passphrase) { $Passphrase = Read-Host -AsSecureString 'Signing key password' }
    $ptr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($Passphrase)
    try {
        & signsis -s "$stem.sis" "..\build\$stem.sisx" $certificatePath $keyPath ([Runtime.InteropServices.Marshal]::PtrToStringBSTR($ptr))
        if ($LASTEXITCODE -ne 0) {throw 'SignSIS failed'}
    } finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($ptr) }
    & signsis -o "..\build\$stem.sisx"
    if ($LASTEXITCODE -ne 0) {throw 'SignSIS cannot read the package'}
    Set-Location $root
    & python tools\verify_sis.py "build\$stem.sisx"
    if ($LASTEXITCODE -ne 0) {throw 'Package verification failed'}
    Copy-Item "build\$stem.sisx" "Internal\$stem.sisx"
    $digest = Get-FileHash "Internal\$stem.sisx" -Algorithm SHA256
    [IO.File]::WriteAllText((Join-Path $root "Internal\$stem.sha256"), $digest.Hash.ToLowerInvariant() + "  $stem.sisx`n", [Text.Encoding]::ASCII)
    $digest
} finally {
    Pop-Location
    $env:PATH = $oldPath
    $env:EPOCROOT = $oldRoot
}
