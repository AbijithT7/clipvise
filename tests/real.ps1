# Shrinks real videos and looks at the results with ffprobe and ffmpeg
param([string]$Exe = 'build\Release\clipvise.exe')
$ErrorActionPreference = 'Stop'
$dir = New-Item -ItemType Directory -Force real
$v = "$dir\with space ğ"; New-Item -ItemType Directory -Force $v | Out-Null
$ff = '-hide_banner', '-loglevel', 'error', '-y'
$x264 = '-c:v', 'libx264', '-preset', 'ultrafast', '-pix_fmt', 'yuv420p'
$loud = '-f', 'lavfi', '-i', 'sine=440:r=48000'
ffmpeg @ff -f lavfi -i 'testsrc2=s=1920x1080:r=60' @loud -t 20 -vf 'noise=alls=18:allf=t' @x264 -b:v 24M -c:a aac "$v\noisy.mp4"
ffmpeg @ff -f lavfi -i 'mandelbrot=s=1280x720:r=30' -t 12 @x264 -b:v 12M "$v\silent.mov"
ffmpeg @ff -f lavfi -i 'testsrc2=s=1920x1080:r=30' @loud -t 10 @x264 -b:v 12M -c:a aac "$v\flat.mp4"
# A phone that is held upright films lying down, and writes into the file how to turn it
foreach ($turn in @(('turned', @(0, 1, 0, -1, 0, 0, 1080, 0)), ('turned back', @(0, -1, 0, 1, 0, 0, 0, 1920)), ('upside down', @(-1, 0, 0, 0, -1, 0, 1920, 1080)))) {
    $bytes = [IO.File]::ReadAllBytes((Resolve-Path "$v\flat.mp4"))
    $at = [Text.Encoding]::GetEncoding(28591).GetString($bytes).IndexOf('tkhd') + 44
    for ($i = 0; $i -lt 8; $i++) {
        $n = [BitConverter]::GetBytes([int]($turn[1][$i] * 65536)); [Array]::Reverse($n)
        $n.CopyTo($bytes, $at + 4 * $i)
    }
    [IO.File]::WriteAllBytes((Join-Path (Resolve-Path $v) "$($turn[0]).mp4"), $bytes)
}
ffmpeg @ff -f lavfi -i 'testsrc2=s=720x1280:r=24' @loud -t 9 @x264 -b:v 10M -c:a libmp3lame "$v\upright.mkv"
Set-Content "$v\no video.mp4" 'this is a text'
$bad = 0
foreach ($name in 'flat', 'turned', 'turned back', 'upside down') {
    Start-Process $Exe "--info `"$v\$name.mp4`"" -Wait -RedirectStandardOutput "$dir\info.txt"
    "$name info: $((Get-Content "$dir\info.txt") -join ' | ')"
    Start-Process $Exe "--picture `"info-$($name -replace ' ', '-').png`" work `"$v\$name.mp4`"" -Wait
}
function Get-Info($file) { ffprobe -v error -show_streams -show_format -of json $file | ConvertFrom-Json }
function Invoke-Vise($limit, $file) {
    $p = Start-Process $Exe "--limit $limit `"$file`"" -Wait -PassThru -RedirectStandardOutput "$dir\out.txt"
    @{ Code = $p.ExitCode; Text = (Get-Content "$dir\out.txt" -Raw -Encoding utf8).Trim() }
}
foreach ($case in @(('noisy.mp4', 8), ('noisy.mp4', 3), ('silent.mov', 2), ('turned.mp4', 3), ('turned back.mp4', 3), ('upside down.mp4', 3), ('upright.mkv', 2.5))) {
    $file = Join-Path $v $case[0]; $limit = $case[1]
    $before = (Get-FileHash $file).Hash
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $r = Invoke-Vise $limit $file
    $took = $clock.Elapsed.TotalSeconds
    if ($r.Code -or !$r.Text) { "FAILED $($case[0]): $($r.Text)"; $bad++; continue }
    $size = (Get-Item -LiteralPath $r.Text).Length
    $a = Get-Info $file; $b = Get-Info $r.Text
    $p = $b.streams | Where-Object codec_type -eq video
    $was = $a.streams | Where-Object codec_type -eq video
    # Both are turned upright by ffmpeg, made equally large, and compared
    $like = ffmpeg -hide_banner -i $r.Text -i $file -filter_complex '[0:v]fps=10,scale=360:360[x];[1:v]fps=10,scale=360:360[y];[x][y]ssim' -f null - 2>&1 | Out-String
    $ssim = if ($like -match 'All:([\d.]+)') { [double]$Matches[1] } else { 0 }
    "{0} under {1} MB: {2:n2} MB, {3}x{4} {5} {6} kbit/s, turned {7} (was {11}, {12}), {8:n1} s, like the original {9:n2}, took {10:n0} s" -f $case[0], $limit, ($size / 1e6), $p.width, $p.height, $p.r_frame_rate, [int]($p.bit_rate / 1000), $p.side_data_list.rotation, [double]$b.format.duration, $ssim, $took, $was.side_data_list.rotation, $was.r_frame_rate
    $problems = @(
        if ($size -gt $limit * 1e6) { 'too large' }
        if ($size -lt $limit * 0.5e6) { 'wastes half of the room' }
        if ([Math]::Abs([double]$a.format.duration - [double]$b.format.duration) -gt 0.4) { 'length' }
        if (@($a.streams | Where-Object codec_type -eq audio).Count -ne @($b.streams | Where-Object codec_type -eq audio).Count) { 'sound' }
        if ($p.codec_name -ne 'h264' -or $p.pix_fmt -ne 'yuv420p') { 'format' }
        if ((Invoke-Expression $p.r_frame_rate) -lt 23) { 'too few pictures' }
        if ($ssim -lt 0.6) { 'it does not look the same' }
        if ((Get-FileHash $file).Hash -ne $before) { 'the original changed' }
    )
    if ($problems) { "FAILED $($case[0]): $($problems -join ', ')"; $bad++ }
}
# What cannot work says so, and leaves nothing behind
foreach ($case in @(('no video.mp4', 10, 'cannot open'), ('missing.mp4', 10, 'cannot open'), ('noisy.mp4', 0.2, 'At most'))) {
    $r = Invoke-Vise $case[1] (Join-Path $v $case[0])
    "$($case[0]): $($r.Text)"
    if ($r.Code -ne 1 -or $r.Text -notmatch $case[2]) { "FAILED $($case[0])"; $bad++ }
}
$r = Invoke-Vise 400 "$v\noisy.mp4"
if ($r.Text -ne (Resolve-Path "$v\noisy.mp4").Path) { "FAILED: a small file was changed: $($r.Text)"; $bad++ }
if (Get-ChildItem $v -Filter *.tmp) { 'FAILED: a half video is left'; $bad++ }
if ($bad) { throw "$bad failed" }
'all passed'
