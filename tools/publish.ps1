# Puts a packaged version on this project's GitHub releases, where players download it and the mod's UPDATE MOD button looks
# for it (src/Updater.h).
#
#   tools\package.ps1                                 builds dist\out\F4Multiplayer-<version>.zip and its -update folder
#   git push origin coop                              the commit it was built from must be on GitHub (GPL: its source)
#   tools\publish.ps1                                 shows what would be published, and changes nothing
#   tools\publish.ps1 -Publish                        publishes it: everyone who starts the game is offered it
#
# Only when Cole asks. A version is published once: raise set_version in xmake.lua for the next. Players' games can only
# read releases of a public repository.
param(
	[switch]$Publish,
	[string]$Repo = 'ColeyBowly/fallout-4-co-op',
	[string]$OutDir = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
. (Join-Path $PSScriptRoot 'release-lib.ps1')
if (-not $OutDir) { $OutDir = Join-Path $root 'dist\out' }

$version = (Select-String -Path xmake.lua -Pattern 'set_version\("([^"]+)"\)').Matches[0].Groups[1].Value
$name = "F4Multiplayer-$version"
$zip = Join-Path $OutDir "$name.zip"
$list = Join-Path $OutDir "$name-update\mod-files.txt"
$bin = Join-Path $OutDir "$name-update\mod-files.bin"
$notes = Join-Path $root "dist\RELEASE-$version.md"
$manifestPath = Join-Path $OutDir "$name.manifest.txt"
foreach ($path in $zip, $list, $bin, $notes, $manifestPath) { if (-not (Test-Path -LiteralPath $path)) { throw "Missing $path (tools\package.ps1 makes the package)" } }

$manifest = Read-KeyValues $manifestPath
if ($manifest['version'] -ne $version) { throw "$manifestPath is for $($manifest['version']), not $version" }
if ($manifest['dirty'] -ne 'false') { throw "$name was packaged from uncommitted changes" }
if ((Get-Sha256 $zip) -ne $manifest['zip_sha256']) { throw "$name.zip is not the one its manifest describes" }
$dll = @(Get-Content -LiteralPath $list | Where-Object { $_ -match ' F4SE/Plugins/F4Multiplayer\.dll$' })
if ($dll.Count -ne 1 -or -not $dll[0].StartsWith("file=$($manifest['dll_sha256'].ToLowerInvariant()) ")) { throw "$list is not of the same build as $name.zip" }
$commit = $manifest['commit']

"$name, built from $commit, to github.com/$Repo as v$version"
$preference = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
$visibility = gh repo view $Repo --json visibility --jq .visibility
gh api "repos/$Repo/commits/$commit" --silent 2>$null
$pushed = $LASTEXITCODE -eq 0
gh release view "v$version" -R $Repo --json tagName 2>$null | Out-Null
$there = $LASTEXITCODE -eq 0
$ErrorActionPreference = $preference
$problems = @()
if ($visibility -ne 'PUBLIC') { $problems += "$Repo is not public: players' games could not read the release" }
if (-not $pushed) { $problems += "the commit is not on GitHub: push it first" }
if ($there) { $problems += "v$version is published already: raise set_version in xmake.lua" }
if ($problems) {
	if ($Publish) { throw "Not published: $($problems -join '; ')" }
	$problems | ForEach-Object { "  to do first: $_" }
	return
}
if (-not $Publish) { 'Ready. Nothing was published: -Publish does.'; return }
gh release create "v$version" $zip $list $bin -R $Repo --target $commit --title "Sole Survivors $version" --notes-file $notes --latest
Assert-Native 'gh release create'
