# Installs and updates for real what tools\package.ps1 made, from a site of its own
# on this computer, before anyone gets it. Only for a computer that is thrown away
# afterwards: it writes in the usual folders too, and removes what is there.
param ([Parameter(Mandatory)] [string] $Published)
$ErrorActionPreference = 'Stop'
function Check ($ok, $what) { if ($ok) { "ok    $what" } else { throw "FAIL  $what" } }
function Same ($a, $b) { (Test-Path -LiteralPath $b) -and (Get-FileHash -LiteralPath $a).Hash -eq (Get-FileHash -LiteralPath $b).Hash }

$tools = Join-Path (Split-Path $PSScriptRoot) 'tools'
$work = Join-Path $env:RUNNER_TEMP "It's a test"
$to = @{ Vst3 = "$work\VST3"; App = "$work\App" }
$in = 'Oreades Limiter.vst3\Contents\x86_64-win\Oreades Limiter.vst3'
$dll = "$($to.Vst3)\$in"
$exe = "$($to.App)\Oreades File Limiter.exe"
$usual = "$env:CommonProgramFiles\VST3"
$usualApp = "$env:LOCALAPPDATA\Programs\Oreades"
$desktop = [Environment]::GetFolderPath('Desktop')

# What was published, on a site of our own: the scripts are the same but for its address.
$real = 'https://github.com/oreadesrec-gif/oreades-limiter/releases/latest/download'
$web = 'http://127.0.0.1:8123'   # not $site, which the script run as one line has too
$www = "$work\www"
New-Item -ItemType Directory $www, "$www\damaged" | Out-Null
Copy-Item "$Published\*" $www
$script = Get-Content "$www\update.ps1" -Raw
Check $script.Contains($real) 'the script knows where versions are published'
Set-Content "$www\update.ps1" $script.Replace($real, $web)
Copy-Item "$www\version.txt" "$www\damaged"
$zip = [IO.File]::ReadAllBytes("$www\Oreades-Limiter-Windows.zip")
[IO.File]::WriteAllBytes("$www\damaged\Oreades-Limiter-Windows.zip", $zip[0..([int]($zip.Length / 2))])
$box = "$env:RUNNER_TEMP\Oreades & it's a test (1)"
Expand-Archive -LiteralPath "$www\Oreades-Limiter-Windows.zip" -DestinationPath $box
$python = (Get-Command python).Source
$server = Start-Process $python -ArgumentList '-m', 'http.server', '8123', '--bind', '127.0.0.1' -WorkingDirectory $www -PassThru -WindowStyle Hidden
$path = $env:Path
try {
    foreach ($i in 1..30) { try { Invoke-WebRequest -UseBasicParsing "$web/version.txt" | Out-Null; break } catch { Start-Sleep 1 } }
    # as on a computer that has neither git nor the GitHub tool
    $env:Path = "$env:SystemRoot\System32;$env:SystemRoot"; $env:GH_TOKEN = ''
    Check (-not (Get-Command gh, git -ErrorAction SilentlyContinue)) 'neither git nor the GitHub tool here'

    & "$www\update.ps1" @to
    Check ((Same "$box\$in" $dll) -and (Same "$box\Oreades File Limiter.exe" $exe)) 'installed where there was nothing, to the last bit'
    Check (Test-Path "$desktop\Oreades File Limiter.lnk") 'with a shortcut'

    $said = & "$www\update.ps1" @to 6>&1 | Out-String
    Check ($said -match 'Already up to date') 'the second time there is nothing to do'

    Set-Content "$($to.Vst3)\Oreades Limiter.vst3\left over.txt" 'old'
    Set-Content $exe 'old'
    Set-Content "$($to.App)\version.txt" '0.0.1'
    foreach ($bad in "$web/damaged", "$web/nowhere", 'http://127.0.0.1:9') {
        $message = ''
        try { & "$www\update.ps1" @to -Site $bad } catch { $message = "$_" }
        $message
        Check ($message -match 'Nothing was changed' -and (Get-Content $exe) -eq 'old' -and (Test-Path "$($to.Vst3)\Oreades Limiter.vst3\left over.txt")) "nothing changes when the download fails ($bad)"
    }
    & "$www\update.ps1" @to
    Check ((Same "$box\Oreades File Limiter.exe" $exe) -and -not (Test-Path "$($to.Vst3)\Oreades Limiter.vst3\left over.txt")) 'an old version is replaced whole'
    Check (@(Get-ChildItem $to.Vst3).Count -eq 1) 'and nothing is left beside it'

    [IO.File]::AppendAllText($dll, 'older')   # not the one about to be installed
    $length = (Get-Item $dll).Length
    $held = [IO.File]::Open($dll, 'Open', 'Read', 'Read')
    $message = ''
    try { & "$www\update.ps1" @to -Force } catch { $message = "$_" }
    $held.Close()
    Check ($message -match 'Close Pyramix' -and (Get-Item $dll).Length -eq $length) 'a plugin in use is left as it is, and said'

    function Clear-Usual { foreach ($one in "$usual\Oreades Limiter.vst3", $usualApp) { if (Test-Path $one) { Remove-Item $one -Recurse -Force } } }
    function Usual { (Same "$box\$in" "$usual\$in") -and (Same "$box\Oreades File Limiter.exe" "$usualApp\Oreades File Limiter.exe") }
    function Start-Bat ($bat) {   # as by a double-click; returns what its window says
        Start-Process -Wait -FilePath $bat -RedirectStandardInput "$env:SystemRoot\win.ini" -RedirectStandardOutput "$env:RUNNER_TEMP\said.txt"
        Get-Content "$env:RUNNER_TEMP\said.txt" -Raw
    }

    Clear-Usual
    Invoke-Expression (Get-Content "$www\update.ps1" -Raw)
    Check (Usual) 'as one line, in the usual folders'

    Clear-Usual
    $text = Get-Content "$tools\Update Oreades.bat" -Raw
    Check $text.Contains($real) 'the .bat knows where versions are published'
    Set-Content "$desktop\Update Oreades.bat" $text.Replace($real, $web) -NoNewline
    $said = Start-Bat "$desktop\Update Oreades.bat"; $said
    Check ((Usual) -and $said -match 'Done') 'by a double-click on Update Oreades.bat, on the desktop'
    $said = Start-Bat "$desktop\Update Oreades.bat"
    Check ($said -match 'Already up to date') 'which then has nothing to do'
    Check (-not (Get-ChildItem $env:TEMP -Filter 'oreades*')) 'and leaves nothing behind'

    Clear-Usual
    $said = Start-Bat "$box\Install Oreades.bat"; $said
    Check ((Usual) -and $said -match 'Done') 'the .zip installs both by itself, to the last bit'
    Check ((Start-Bat "$box\Install Oreades.bat") -match 'Done') 'and again over itself'
    Check ((Start-Bat "$desktop\Update Oreades.bat") -match 'Already up to date') 'after which the update knows what is there'
    New-Item -ItemType Directory "$work\alone" | Out-Null
    Copy-Item "$tools\Install Oreades.bat" "$work\alone"
    Check ((Start-Bat "$work\alone\Install Oreades.bat") -match 'Extract All') 'started inside the .zip, it says what to do'
}
finally { $env:Path = $path; Stop-Process $server }
