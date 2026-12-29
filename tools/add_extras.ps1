# The two things a player may add to the game's main menu, from files of their own: the making of (a film) and the
# printed manual. setup.ps1 runs this when it is given them (-MakingOf, -Manual); it also runs by itself:
#
#   .\tools\add_extras.ps1 -MakingOf "D:\Games\making of.mp4" -Manual "D:\Games\manual.pdf"
#
# -MakingOf: a film Windows can play (.mp4, .mkv, .avi...: converted by film_to_pss.exe) or one in the game's own format (.pss).
# -Manual: a PDF, or a folder of pictures (.jpg / .png; one folder inside it for each language works too: es, en...).
# -Language: the manual's (en, fr, es, de, it). Without it: from the file's name, else Windows' language, else English.
# -Game: the folder with the disc's files (found by itself). -Replace: over what is there already.
#
# What goes wrong is said and left out: the game plays the same without either. Exit code 0: all that was asked for is there.
param([string]$MakingOf = '', [string]$Manual = '', [ValidateSet('', 'en', 'fr', 'es', 'de', 'it')][string]$Language = '', [string]$Game = '', [switch]$Replace)
$ErrorActionPreference = 'Stop'
$port = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'install_layout.ps1')
if (-not $Game) { $Game = Get-GameDataDir $port }
if (-not (Test-Path -LiteralPath $Game -PathType Container)) { Write-Host "extras: the game's folder is not there yet: $Game"; exit 1 }
$missing = 0

# "es" for "Transformers - Instrucciones.pdf"; a name that says nothing leaves it to Windows' own language.
function Get-ManualLanguage([string]$Name) {
    $n = ' ' + ([IO.Path]::GetFileNameWithoutExtension($Name).ToLowerInvariant() -replace '[^a-z]+', ' ') + ' '
    if ($n -match ' (es|esp|spa|spanish|espa.*|castellano|instrucciones) ') { return 'es' }
    if ($n -match ' (fr|fra|french|fran.*|manuel|notice) ') { return 'fr' }
    if ($n -match ' (de|ger|deu|german|deutsch|anleitung|handbuch|spielanleitung) ') { return 'de' }
    if ($n -match ' (it|ita|italian|italiano|manuale|istruzioni) ') { return 'it' }
    if ($n -match ' (en|eng|us|usa|uk|english|ntsc) ') { return 'en' }
    $own = (Get-UICulture).TwoLetterISOLanguageName
    if ($own -in 'en', 'fr', 'es', 'de', 'it') { return $own }
    return 'en'
}

# The converter, built the first time it is needed (build.ps1 makes it with the game).
function Get-FilmTool {
    $tool = Join-Path $port 'out\film_to_pss\film_to_pss.exe'
    if (-not (Test-Path -LiteralPath $tool)) { & (Join-Path $PSScriptRoot 'film_to_pss\build.ps1') | Out-Null }
    return $tool
}

if ($MakingOf) {
    $to = Join-Path $Game 'FMV\MAKINGOF.PSS'
    $part = "$to.new"
    try {
        if ((Test-Path -LiteralPath $to) -and -not $Replace) { Write-Host 'The making of is there already.' }
        else {
            if (-not (Test-Path -LiteralPath $MakingOf -PathType Leaf)) { throw "no such file: $MakingOf" }
            New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
            Write-Host "Adding the making of: $(Split-Path $MakingOf -Leaf)"
            if ([IO.Path]::GetExtension($MakingOf) -eq '.pss') { Copy-Item -LiteralPath $MakingOf -Destination $part -Force }
            else {
                $tool = Get-FilmTool
                $said = -1; $last = ''
                # (its lines: "@ <done> <total>" as it goes, words at the end)
                $ErrorActionPreference = 'Continue'
                & $tool $MakingOf $part --progress | ForEach-Object {
                    if ("$_" -match '^@ (\d+) (\d+)$') {
                        $percent = if ([double]$Matches[2] -gt 0) { [int][Math]::Floor(100 * [double]$Matches[1] / [double]$Matches[2]) } else { 0 }
                        if ($percent -ge $said + 5) { $said = $percent; Write-Host "converting the making of: $percent%" }
                    } elseif ("$_".Trim()) { $last = "$_".Trim() }
                }
                $code = $LASTEXITCODE
                $ErrorActionPreference = 'Stop'
                if ($code -ne 0 -or -not (Test-Path -LiteralPath $part)) { throw "the film could not be converted ($(if ($last) { $last } else { "film_to_pss $code" }))" }
            }
            Move-Item -LiteralPath $part -Destination $to -Force
            Write-Host 'The making of is in the main menu.'
        }
    } catch {
        $missing++
        Remove-Item -LiteralPath $part -Force -ErrorAction SilentlyContinue
        Write-Host "The making of was left out: $($_.Exception.Message). You can add it later." -ForegroundColor Yellow
    }
}

if ($Manual) {
    $work = Join-Path $port 'runs\temp\manual_setup'
    try {
        if (-not (Test-Path -LiteralPath $Manual)) { throw "no such file: $Manual" }
        # (each language's pages: a folder may hold more than one)
        $each = @()
        if (Test-Path -LiteralPath $Manual -PathType Container) {
            $each = @('en', 'fr', 'es', 'de', 'it' | Where-Object { Test-Path -LiteralPath (Join-Path $Manual $_) -PathType Container } | ForEach-Object { , @($_, (Join-Path $Manual $_)) })
        }
        if (-not $each.Count) { $each = @(, @($(if ($Language) { $Language } else { Get-ManualLanguage (Split-Path $Manual -Leaf) }), $Manual)) }
        foreach ($one in $each) {
            $to = Join-Path $Game "MANUAL\$($one[0])"
            if ((Test-Path -LiteralPath $to) -and @(Get-ChildItem -LiteralPath $to -File).Count -and -not $Replace) { Write-Host "The manual is there already ($($one[0]))."; continue }
            Write-Host "Adding the manual ($($one[0])): $(Split-Path $Manual -Leaf)"
            # (whole, or not there: made aside, then moved in)
            if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
            New-Item -ItemType Directory -Force $work | Out-Null
            $ErrorActionPreference = 'Continue'
            $said = @(& powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'manual_pages\manual_pages.ps1') $one[1] -Language $one[0] -Game $work)
            $code = $LASTEXITCODE
            $ErrorActionPreference = 'Stop'
            if ($code -ne 0) { throw "its pages could not be made ($($said | Where-Object { $_ -notmatch '^pages ' } | Select-Object -Last 1))" }
            New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
            if (Test-Path -LiteralPath $to) { Remove-Item -LiteralPath $to -Recurse -Force }
            Move-Item -LiteralPath (Join-Path $work "MANUAL\$($one[0])") -Destination $to
            Write-Host 'The manual is in the main menu.'
        }
    } catch {
        $missing++
        Write-Host "The manual was left out: $($_.Exception.Message). You can add it later." -ForegroundColor Yellow
    } finally {
        if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue }
    }
}
exit $(if ($missing) { 1 } else { 0 })
