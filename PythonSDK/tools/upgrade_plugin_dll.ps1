# Repair an already-published Python plugin DLL:
#   swap in the new C++ shell AND the new payload xlz_sdk.py / xlz_constants.py
#   (the shell alone cannot fix the 4-byte vs 8-byte argument-width bug).
#
# Usage: drag a plugin DLL (or a whole plugin folder) onto the .bat next to this file.
# NOTE: keep this file pure ASCII - Windows PowerShell 5.1 reads *.ps1 as ANSI
#       when there is no BOM, so any non-ASCII byte here would corrupt parsing.
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Paths)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$tool = Join-Path $here 'upgrade_plugin_dll.py'
if (-not (Test-Path $tool)) { Write-Host '[ERROR] upgrade_plugin_dll.py is missing next to this script' -ForegroundColor Red; exit 1 }

function Find-Python {
    param([string[]]$Anchors)
    if ($env:XLZ_PYTHON -and (Test-Path $env:XLZ_PYTHON)) { return $env:XLZ_PYTHON }

    # 1) the interpreter shipped inside the framework:
    #    <framework>\main\corn\python\python.exe  (or corn\python, or python)
    $rels = @('python\python.exe', 'corn\python\python.exe', 'main\corn\python\python.exe',
              '..\python\python.exe', '..\corn\python\python.exe', '..\main\corn\python\python.exe')
    foreach ($anchor in $Anchors) {
        if (-not $anchor) { continue }
        $dir = $anchor
        for ($i = 0; $i -lt 8; $i++) {
            foreach ($rel in $rels) {
                $p = Join-Path $dir $rel
                if (Test-Path $p) { return (Resolve-Path $p).Path }
            }
            $parent = Split-Path -Parent $dir
            if (-not $parent -or $parent -eq $dir) { break }
            $dir = $parent
        }
    }

    # 2) python on PATH
    foreach ($name in @('python.exe', 'python3.exe')) {
        $c = Get-Command $name -ErrorAction SilentlyContinue
        if ($c) { return $c.Source }
    }
    # 3) official installer locations
    $roots = @("$env:LOCALAPPDATA\Programs\Python", "$env:ProgramFiles", "${env:ProgramFiles(x86)}")
    foreach ($r in $roots) {
        $hit = Get-ChildItem -Path (Join-Path $r 'Python3*\python.exe') -ErrorAction SilentlyContinue |
               Sort-Object FullName -Descending | Select-Object -First 1
        if ($hit) { return $hit.FullName }
    }
    # 4) the py launcher
    $py = Get-Command py -ErrorAction SilentlyContinue
    if ($py) { return "$($py.Source) -3" }
    return $null
}

if (-not $Paths -or $Paths.Count -eq 0) {
    Write-Host 'Usage: drag your plugin DLL (or plugin folder) onto this file.' -ForegroundColor Yellow
    exit 1
}

# Directories of the dropped items - the framework interpreter usually sits near them
$PathDirs = @()
foreach ($p in $Paths) {
    if (Test-Path $p -PathType Container) { $PathDirs += (Resolve-Path $p).Path }
    elseif (Test-Path $p) { $PathDirs += (Split-Path -Parent (Resolve-Path $p).Path) }
}

$python = Find-Python -Anchors (@($here) + $PathDirs)
if (-not $python) {
    Write-Host '[ERROR] Python interpreter not found.' -ForegroundColor Red
    Write-Host '  Option 1: close the framework and run upgrade_plugin_dll.py with any python.exe'
    Write-Host '  Option 2: set env var XLZ_PYTHON to your python.exe'
    Write-Host '            (the framework ships one at <framework>\main\corn\python\python.exe)'
    exit 1
}
$env:PYTHONIOENCODING = 'utf-8'   # keep the Python side's Chinese output readable
$env:PYTHONUTF8 = '1'
Write-Host "Python: $python"

# Expand folders -> every DLL that carries the XLZPYZIP footer
$targets = @()
foreach ($p in $Paths) {
    if (Test-Path $p -PathType Container) {
        Get-ChildItem -LiteralPath $p -Filter '*.dll' | ForEach-Object {
            try {
                $fs = [IO.File]::OpenRead($_.FullName)
                $fs.Seek(-32, [IO.SeekOrigin]::End) | Out-Null
                $buf = New-Object byte[] 8; [void]$fs.Read($buf, 0, 8); $fs.Dispose()
                if ([Text.Encoding]::ASCII.GetString($buf) -eq 'XLZPYZIP') { $targets += $_.FullName }
            } catch { }
        }
    } else { $targets += (Resolve-Path $p).Path }
}

if ($targets.Count -eq 0) { Write-Host '[ERROR] no upgradable plugin DLL found (missing XLZPYZIP footer)' -ForegroundColor Red; exit 1 }

$fail = 0
foreach ($t in $targets) {
    Write-Host ""
    Write-Host "==> $t" -ForegroundColor Cyan
    $parts = $python -split ' '
    $exe = $parts[0]; $pre = @(); if ($parts.Count -gt 1) { $pre = $parts[1..($parts.Count - 1)] }
    & $exe @pre $tool $t
    if ($LASTEXITCODE -ne 0) { $fail++; Write-Host "[FAILED] $t" -ForegroundColor Red }
}

Write-Host ""
if ($fail -eq 0) { Write-Host 'Done. Original files are backed up as *.bak - you can copy them back now.' -ForegroundColor Green }
else { Write-Host "$fail file(s) failed, see the errors above." -ForegroundColor Yellow }
exit $fail
