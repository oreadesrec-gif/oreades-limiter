# Puts together what is published for a version: the .zip, with all it takes to
# install from it, and the two files that the update script reads beside it.
param (
    [Parameter(Mandatory)] [string] $Plugin,    # the .vst3 folder
    [Parameter(Mandatory)] [string] $Program,   # the application
    [Parameter(Mandatory)] [string] $To
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if ((Get-Content "$root\CMakeLists.txt" -Raw) -notmatch 'project\(\w+ VERSION ([\d.]+)') { throw 'No version in CMakeLists.txt' }
New-Item -ItemType Directory $To | Out-Null
Set-Content "$To\version.txt" $Matches[1]
Copy-Item "$PSScriptRoot\update.ps1" $To

$in = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid())
New-Item -ItemType Directory $in | Out-Null
Copy-Item -LiteralPath $Plugin, $Program -Destination $in -Recurse
Copy-Item "$PSScriptRoot\Install Oreades.bat", "$PSScriptRoot\Update Oreades.bat", "$PSScriptRoot\update.ps1", "$To\version.txt", "$root\assets\Figtree-LICENSE.txt" $in
# not Compress-Archive, which writes the names of folders in a way that only Windows reads
& "$env:SystemRoot\System32\tar.exe" -a -c -f "$(Resolve-Path $To)\Oreades-Limiter-Windows.zip" -C $in (Get-ChildItem $in -Name)
if ($LASTEXITCODE -ne 0) { throw 'The .zip could not be made' }
Remove-Item $in -Recurse
