<#
.SYNOPSIS
    Publishes this edition's setup as a GitHub release (.github\workflows\edition-release.yml runs it for a tag).

.DESCRIPTION
    The release holds no game: only the program that builds it on the player's PC from their own disc.
      Transformers-Armada-Windows.zip   the setup as "Instalar - Install.exe", and how to use it
      tfa-setup.exe                     the same program: an installed copy brings its own up to date with it
                                        (tools\setup_refresh.ps1)
      SHA256SUMS.txt                    both files' SHA-256
    The names have no version in them, so releases/latest/download/<name> is always the newest.

    The tag says which kind it is: v<EDITION> (v0.20), or v<EDITION>-<n> for a later build of it, is a release;
    anything else after the number (v0.20-beta1) is a pre-release, which installed copies do not take.

    -PackageOnly makes the files and publishes nothing.

.EXAMPLE
    .\installer\publish_edition.ps1 -Exe installer\target\release\tfa-setup.exe -Tag v0.20 -PackageOnly
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    [string]$Tag = "",
    [string]$Commit = "",
    [string]$Repo = "Blitzjoans/tfa-recomp-preservation",
    [string]$Out = "",
    [switch]$PackageOnly
)
$ErrorActionPreference = "Stop"
$top = Split-Path $PSScriptRoot -Parent
$edition = (Get-Content -LiteralPath (Join-Path $top "EDITION") -TotalCount 1).Trim()
if (-not $Tag) { $Tag = "v$edition" }
$m = [regex]::Match($Tag, '^v(\d+\.\d+)(-[A-Za-z0-9.]+)?$')
if (-not $m.Success -or $m.Groups[1].Value -ne $edition) { throw "the tag $Tag does not go with the EDITION file ($edition): v$edition, v$edition-2 or v$edition-beta1" }
$beta = $m.Groups[2].Success -and $m.Groups[2].Value -notmatch '^-\d+$'
if (-not (Test-Path -LiteralPath $Exe -PathType Leaf)) { throw "no such file: $Exe" }
if (-not $Commit) { $Commit = "$(& git -C $top rev-parse HEAD)".Trim() }

# --- the files
if (-not $Out) { $Out = Join-Path $PSScriptRoot "target\edition" }
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force }
$inside = New-Item -ItemType Directory -Force (Join-Path $Out "zip")
Copy-Item -LiteralPath $Exe -Destination (Join-Path $inside "Instalar - Install.exe")
# (Notepad's own line ends and mark: the text has accents)
$text = [IO.File]::ReadAllText((Join-Path $PSScriptRoot "release\LEEME - README.txt")) -replace "`r?`n", "`r`n"
[IO.File]::WriteAllText((Join-Path $inside "LEEME - README.txt"), $text, (New-Object Text.UTF8Encoding $true))
$zip = Join-Path $Out "Transformers-Armada-Windows.zip"
Compress-Archive -Path (Join-Path $inside "*") -DestinationPath $zip
$setup = Join-Path $Out "tfa-setup.exe"
Copy-Item -LiteralPath $Exe -Destination $setup
$sums = Join-Path $Out "SHA256SUMS.txt"
$lines = $zip, $setup | ForEach-Object { "{0}  {1}" -f (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLowerInvariant(), (Split-Path $_ -Leaf) }
[IO.File]::WriteAllText($sums, ($lines -join "`n") + "`n", [Text.Encoding]::ASCII)

# --- the notes
$notes = Join-Path $Out "notes.md"
$version = (Get-Content -LiteralPath (Join-Path $top "VERSION") -TotalCount 1).Trim()
$body = [IO.File]::ReadAllText((Join-Path $PSScriptRoot "release\notes.md"))
foreach ($pair in @(@("@REPO@", $Repo), @("@COMMIT@", $Commit), @("@SHORT@", $Commit.Substring(0, 7)), @("@VERSION@", $version))) { $body = $body.Replace($pair[0], $pair[1]) }
if ($beta) { $body = "> **Versión de prueba / test version.**`n`n" + $body }
[IO.File]::WriteAllText($notes, $body, (New-Object Text.UTF8Encoding $false))

Write-Host "publish_edition: $Tag ($(if ($beta) { 'a pre-release' } else { 'a release, the latest' })) at $Commit"
$lines | ForEach-Object { Write-Host "  $_" }
if ($PackageOnly) { return }
$kind = if ($beta) { "--prerelease" } else { "--latest" }
& gh release create $Tag $zip $setup $sums --repo $Repo --verify-tag --title "Transformers Armada $($Tag.Substring(1))" --notes-file $notes $kind
if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }
Write-Host "publish_edition: $Tag published."
