# Installs or updates the Oreades Limiter plugin and the Oreades File Limiter
# application, from the last version published on GitHub. No account is needed.
# In PowerShell:
#
#   irm https://raw.githubusercontent.com/oreadesrec-gif/oreades-limiter/claude/friendly-knuth-uwfhrt/tools/update.ps1 | iex
#
# With -From, installs what is in that folder instead, without any download: this
# is what "Install Oreades.bat" does with the files that come with it.
param (
    [string] $Vst3 = (Join-Path $(if ($env:CommonProgramW6432) { $env:CommonProgramW6432 } else { $env:CommonProgramFiles }) 'VST3'),
    [string] $App = (Join-Path $env:LOCALAPPDATA 'Programs\Oreades'),
    [string] $From = '',
    [string] $Site = 'https://github.com/oreadesrec-gif/oreades-limiter/releases/latest/download',
    [switch] $Force
)

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    $plugin = Join-Path $Vst3 'Oreades Limiter.vst3'
    $program = Join-Path $App 'Oreades File Limiter.exe'
    $mark = Join-Path $App 'version.txt'
    $temp = Join-Path ([IO.Path]::GetTempPath()) ('oreades-' + [guid]::NewGuid())

    # Puts the new one in place of the old one, or leaves the old one as it was.
    function Swap ([string] $new, [string] $place) {
        $ErrorActionPreference = 'Stop'
        $old = "$place.old"
        New-Item -ItemType Directory -Force (Split-Path $place) | Out-Null
        if (Test-Path -LiteralPath $place) {
            if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force }
            Move-Item -LiteralPath $place -Destination $old
        }
        try { Copy-Item -LiteralPath $new -Destination $place -Recurse }
        catch {
            if (Test-Path -LiteralPath $place) { Remove-Item -LiteralPath $place -Recurse -Force }
            if (Test-Path -LiteralPath $old) { Move-Item -LiteralPath $old -Destination $place }
            throw
        }
        if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force -ErrorAction SilentlyContinue }
    }

    function Get-Published ([string] $name) {
        $to = Join-Path $temp $name
        Invoke-WebRequest -UseBasicParsing -Uri "$Site/$name" -OutFile $to
        $to
    }

    try {
        New-Item -ItemType Directory -Force $temp | Out-Null
        if (-not $From) {
            [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
            try { $last = Get-Content (Get-Published 'version.txt') -TotalCount 1 }
            catch { throw "The last version could not be looked up: $($_.Exception.Message) Check the internet connection, then try again. Nothing was changed." }
            Write-Host "Last version: $last"
            if (-not $Force -and (Test-Path $mark) -and (Get-Content $mark -TotalCount 1) -eq $last -and (Test-Path $plugin) -and (Test-Path $program)) {
                Write-Host 'Already up to date.' -ForegroundColor Green
                return
            }
        }
        $running = Get-Process 'Oreades File Limiter' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $program }
        if ($running) { throw 'Oreades File Limiter is open. Close it, then try again. Nothing was changed.' }

        if (-not $From) {
            Write-Host 'Downloading...'
            $From = Join-Path $temp 'new'
            try { Expand-Archive -LiteralPath (Get-Published 'Oreades-Limiter-Windows.zip') -DestinationPath $From }
            catch { throw "The download failed: $($_.Exception.Message) Try again. Nothing was changed." }
        }
        $newPlugin = Join-Path $From 'Oreades Limiter.vst3'
        $newProgram = Join-Path $From 'Oreades File Limiter.exe'
        foreach ($one in $newPlugin, $newProgram) {
            if (-not (Test-Path -LiteralPath $one)) {
                throw "$(Split-Path $one -Leaf) is not next to this file. Right-click the .zip, choose Extract All, and start the installer from the folder that opens. Nothing was changed."
            }
        }

        # from a place that the administrator sees too, which a network drive is not
        Copy-Item -LiteralPath $newPlugin -Destination $temp -Recurse
        $newPlugin = Join-Path $temp 'Oreades Limiter.vst3'

        # --- the plugin: its folder belongs to the administrator, so Windows asks
        # in a script of its own, in plain sight: a hidden or encoded command looks like a virus.
        $quote = { param ($t) "'" + $t.Replace("'", "''") + "'" }
        $script = Join-Path $temp 'plugin.ps1'
        "function Swap {`n$(${function:Swap})`n}`ntry { Swap $(& $quote $newPlugin) $(& $quote $plugin) } catch { exit 1 }" | Set-Content -LiteralPath $script -Encoding UTF8
        $start = @{ FilePath = 'powershell.exe'; Wait = $true; ArgumentList = '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$script`"" }
        $me = New-Object Security.Principal.WindowsPrincipal ([Security.Principal.WindowsIdentity]::GetCurrent())
        if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { $start.Verb = 'RunAs'; Write-Host 'Windows will ask for permission to change the plugin folder.' }
        try { Start-Process @start } catch { throw 'Permission was not given. Nothing was changed.' }
        # what counts is what is there now
        $inside = 'Contents\x86_64-win\Oreades Limiter.vst3'
        $there = Join-Path $plugin $inside
        if (-not (Test-Path -LiteralPath $there) -or (Get-FileHash -LiteralPath $there).Hash -ne (Get-FileHash -LiteralPath (Join-Path $newPlugin $inside)).Hash) {
            throw 'The plugin could not be replaced: it is probably in use. Close Pyramix, then try again. The old version is still in place.'
        }

        # --- the application, and its shortcuts
        Swap $newProgram $program
        $shell = New-Object -ComObject WScript.Shell
        foreach ($where in 'Desktop', 'Programs') {
            $link = $shell.CreateShortcut((Join-Path ([Environment]::GetFolderPath($where)) 'Oreades File Limiter.lnk'))
            $link.TargetPath = $program
            $link.WorkingDirectory = $App
            $link.Save()
        }
        $which = Join-Path $From 'version.txt'
        if (Test-Path -LiteralPath $which) { Copy-Item -LiteralPath $which -Destination $mark -Force } else { Remove-Item $mark -ErrorAction SilentlyContinue }
        Remove-Item (Join-Path $App 'build.txt') -ErrorAction SilentlyContinue   # what the first versions of this script left
    }
    finally { if (Test-Path $temp) { Remove-Item $temp -Recurse -Force -ErrorAction SilentlyContinue } }

    Write-Host 'Done.' -ForegroundColor Green
    Write-Host "  Plugin      : $plugin"
    Write-Host "  Application : $program (shortcut on the desktop)"
}
