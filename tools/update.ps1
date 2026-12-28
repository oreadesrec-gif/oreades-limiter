# Installs or updates the Oreades Limiter plugin and the Oreades File Limiter
# application, from the last build that passed its tests. In PowerShell:
#
#   irm https://raw.githubusercontent.com/oreadesrec-gif/oreades-limiter/claude/friendly-knuth-uwfhrt/tools/update.ps1 | iex
#
# The first time, it asks to install the GitHub command-line tool and to sign in:
# GitHub only gives builds to people who are signed in.
#
# With -From, installs what is in that folder instead, without GitHub: this is
# what "Install Oreades.bat" does with the files that come with it.
param (
    [string] $Vst3 = (Join-Path $(if ($env:CommonProgramW6432) { $env:CommonProgramW6432 } else { $env:CommonProgramFiles }) 'VST3'),
    [string] $App = (Join-Path $env:LOCALAPPDATA 'Programs\Oreades'),
    [string] $From = '',
    [switch] $Force
)

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    $repo = 'oreadesrec-gif/oreades-limiter'
    $plugin = Join-Path $Vst3 'Oreades Limiter.vst3'
    $program = Join-Path $App 'Oreades File Limiter.exe'
    $mark = Join-Path $App 'build.txt'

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

    $id = ''
    if (-not $From) {
        # --- the GitHub tool, and who is asking
        $gh = (Get-Command gh -ErrorAction SilentlyContinue).Source
        $usual = Join-Path $env:ProgramFiles 'GitHub CLI\gh.exe'
        if (-not $gh -and (Test-Path $usual)) { $gh = $usual }
        if (-not $gh) {
            if ((Read-Host 'The GitHub command-line tool is needed to download the builds. Install it now? (y/n)') -notmatch '^[yo]') { throw 'Nothing was changed.' }
            if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { throw 'Windows cannot install it by itself here. Get it from https://cli.github.com, then try again.' }
            winget install --id GitHub.cli --exact --source winget
            if (-not (Test-Path $usual)) { throw 'The GitHub tool was not installed. Get it from https://cli.github.com, then try again.' }
            $gh = $usual
        }
        cmd /c "`"$gh`" auth status >nul 2>&1"
        if ($LASTEXITCODE -ne 0) {
            Write-Host 'Sign in to GitHub in the page that opens (only this once).'
            & $gh auth login --hostname github.com --git-protocol ssh --skip-ssh-key --web   # with https it would look for git, which may not be there
            if ($LASTEXITCODE -ne 0) { throw 'Not signed in to GitHub. Nothing was changed.' }
        }

        # --- the last build that passed
        $json = & $gh run list --repo $repo --workflow build.yml --status success --event push --limit 1 --json 'databaseId,displayTitle'
        if ($LASTEXITCODE -ne 0) { throw 'GitHub did not answer. Nothing was changed.' }
        $run = @($json | ConvertFrom-Json)[0]
        if (-not $run) { throw 'No build was found. Nothing was changed.' }
        $id = [string] $run.databaseId
        Write-Host "Last version: $($run.displayTitle)"
        if (-not $Force -and (Test-Path $mark) -and (Get-Content $mark -TotalCount 1) -eq $id -and (Test-Path $plugin) -and (Test-Path $program)) {
            Write-Host 'Already up to date.' -ForegroundColor Green
            return
        }
    }
    $running = Get-Process 'Oreades File Limiter' -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $program }
    if ($running) { throw 'Oreades File Limiter is open. Close it, then try again. Nothing was changed.' }

    $temp = Join-Path ([IO.Path]::GetTempPath()) ('oreades-' + [guid]::NewGuid())
    try {
        if (-not $From) {
            Write-Host 'Downloading...'
            foreach ($one in 'Oreades-Limiter-VST3-Windows', 'Oreades-File-Limiter-Windows') {
                & $gh run download $id --repo $repo --name $one --dir (Join-Path $temp $one)
                if ($LASTEXITCODE -ne 0) { throw "$one could not be downloaded. Nothing was changed." }
            }
            $newPlugin = Join-Path $temp 'Oreades-Limiter-VST3-Windows\Oreades Limiter.vst3'
            $newProgram = Join-Path $temp 'Oreades-File-Limiter-Windows\Oreades File Limiter.exe'
        }
        else {
            $newPlugin = Join-Path $From 'Oreades Limiter.vst3'
            $newProgram = Join-Path $From 'Oreades File Limiter.exe'
        }
        foreach ($one in $newPlugin, $newProgram) {
            if (-not (Test-Path -LiteralPath $one)) {
                if ($From) { throw "$(Split-Path $one -Leaf) is not next to this file. Right-click the .zip, choose Extract All, and start the installer from the folder that opens. Nothing was changed." }
                throw "The download is not complete: $one is missing. Nothing was changed."
            }
        }

        if ($From) {   # from a place that the administrator sees too, which a network drive is not
            New-Item -ItemType Directory -Force $temp | Out-Null
            Copy-Item -LiteralPath $newPlugin -Destination $temp -Recurse
            $newPlugin = Join-Path $temp 'Oreades Limiter.vst3'
        }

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
        if ($id) { Set-Content -Path $mark -Value $id } else { Remove-Item $mark -ErrorAction SilentlyContinue }
    }
    finally { if (Test-Path $temp) { Remove-Item $temp -Recurse -Force -ErrorAction SilentlyContinue } }

    Write-Host 'Done.' -ForegroundColor Green
    Write-Host "  Plugin      : $plugin"
    Write-Host "  Application : $program (shortcut on the desktop)"
}
