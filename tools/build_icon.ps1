# The 32x32 cartridge banner uses 4x4 character cells, 4 bits per pixel.
param([string]$Rom = "$PSScriptRoot\..\gamedata\rom.nds", [string]$Out = "$PSScriptRoot\..\build")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$stream = [IO.File]::OpenRead((Resolve-Path -LiteralPath $Rom).Path)
$reader = [IO.BinaryReader]::new($stream)
try {
    $stream.Position = 0x68
    $offset = $reader.ReadUInt32()
    $stream.Position = $offset + 0x20
    $tiles = $reader.ReadBytes(512)
    $palette = @()
    foreach ($index in 0..15) {
        $word = [int]$reader.ReadUInt16()
        $palette += [Drawing.Color]::FromArgb([int](255*($word -band 31)/31),
            [int](255*(($word -shr 5) -band 31)/31),[int](255*(($word -shr 10) -band 31)/31))
    }
} finally { $reader.Dispose() }
$rgb = [Drawing.Bitmap]::new(32,32,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
$mask = [Drawing.Bitmap]::new(32,32,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
try {
    foreach ($y in 0..31) {
        foreach ($x in 0..31) {
            $tile = ($y -shr 3)*4 + ($x -shr 3)
            $byte = [int]$tiles[$tile*32 + ($y -band 7)*4 + (($x -band 7) -shr 1)]
            $idx = ($byte -shr (4*($x -band 1))) -band 15
            $rgb.SetPixel($x,$y,$palette[$idx])
            if ($idx) { $mask.SetPixel($x,$y,[Drawing.Color]::White) }
        }
    }
    $rgb.Save("$Out\icon.bmp",[Drawing.Imaging.ImageFormat]::Bmp)
    $mask.Save("$Out\icon_mask_soft.bmp",[Drawing.Imaging.ImageFormat]::Bmp)
    $rgb.Save("$Out\cartridge.png",[Drawing.Imaging.ImageFormat]::Png)
} finally { $rgb.Dispose(); $mask.Dispose() }
Push-Location $Out
try {
    mifconv oeds.mif /E /c24,8 icon.bmp
    if ($LASTEXITCODE -ne 0 -or (Get-Item oeds.mbm).Length -lt 100) {throw 'Failed to build S60 icon'}
} finally { Pop-Location }
