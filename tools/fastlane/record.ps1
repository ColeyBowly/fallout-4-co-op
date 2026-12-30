# Records our own player walking or running a course in the running game, as a path F4MPBot can play back (--replay, bot/Replay.h).
#
#   tools\fastlane\record.ps1 -Points '-88681,90850','-88700,90600' -Out edge.replay [-Speed 0.4] [-Trace edge.csv]
#
# Needs bDevChannel = true and a loaded save. Each point is reached with the dev command walkto (the pad's stick, so the
# game's own movement). Speed 1 runs, about 0.4 walks. -Trace keeps the raw trace too, for tools\rig\jitter.awk's V line.
param(
	[Parameter(Mandatory = $true)][string[]]$Points,
	[Parameter(Mandatory = $true)][string]$Out,
	[double]$Speed = 1,
	[int]$TimeoutS = 10,
	[string]$Trace = ''
)
$ErrorActionPreference = 'Stop'
$folder = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout4\F4SE'
$inv = [Globalization.CultureInfo]::InvariantCulture
$client = New-Object Net.Sockets.TcpClient
$client.Connect('127.0.0.1', 7790)
try {
	$stream = $client.GetStream(); $stream.ReadTimeout = 10000
	$writer = New-Object IO.StreamWriter $stream; $writer.NewLine = "`n"; $writer.AutoFlush = $true
	$reader = New-Object IO.StreamReader $stream
	function Send([string]$Command) { $writer.WriteLine($Command); "$($reader.ReadLine())" }
	if ((Send "auth $((Get-Content (Join-Path $folder 'F4Multiplayer_dev.token') -Raw).Trim())") -ne 'ok') { throw 'the dev channel refused the token' }
	$reply = Send 'trace start 60 probe'
	if ($reply -notlike 'tracing*') { throw $reply }
	try {
		foreach ($point in $Points) {
			$x, $y = $point -split ','
			[void](Send "walkto $x $y $($Speed.ToString($inv)) 30 $TimeoutS")
			$until = (Get-Date).AddSeconds($TimeoutS + 3)
			do { Start-Sleep -Milliseconds 100; $state = Send 'walkto' } while ($state -notlike 'not walking*' -and (Get-Date) -lt $until)
			"$point`: $state"
		}
	} finally { [void](Send 'walkto stop'); Send 'trace stop' }
} finally { $client.Close() }

$csv = Join-Path $folder 'F4Multiplayer_trace.csv'
if ($Trace) { Copy-Item $csv $Trace -Force }
$first = $null; $lines = New-Object Collections.Generic.List[string]
$lines.Add('# ms x y z heading speed moveMode flags direction (tools\fastlane\record.ps1)')
foreach ($row in Get-Content $csv) {
	$f = $row.Split(',')
	if ($f.Count -lt 13 -or $f[1] -ne 'sme') { continue }
	$ms = [double]::Parse($f[0], $inv); if ($null -eq $first) { $first = $ms }
	$direction = [double]::Parse($f[7], $inv); $direction -= [Math]::Floor($direction)
	$flags = if ($f[11] -eq '1') { 2 } else { 0 }  # kSneaking
	$lines.Add(('{0} {1} {2} {3} {4} {5} {6} {7:X} {8}' -f [int]($ms - $first), $f[2], $f[3], $f[4], $f[5], $f[6], $f[12], $flags, ([int][Math]::Round($direction * 256) % 256)))
}
if ($lines.Count -lt 3) { throw 'the trace held no rows of our player' }
[IO.File]::WriteAllLines([IO.Path]::GetFullPath([IO.Path]::Combine((Get-Location).Path, $Out)), $lines)
"$($lines.Count - 1) samples -> $Out"
