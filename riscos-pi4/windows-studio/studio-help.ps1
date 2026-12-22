# Run under PowerShell 7. Only the release maintainer needs this generator.
param([switch]$Portable)
$ErrorActionPreference="Stop"
$guide=[IO.File]::ReadAllText((Join-Path $PSScriptRoot "Studio-guide.md"))
$target="Studio-guide"
if ($Portable) {
    $target="Portable-guide"
    $guide=$guide.Replace('Shut down RISC OS in any earlier emulator using the same SD first. The existing [CPU launcher](Start-Pi4-CPU.cmd) remains available.',
        'Extract the full ZIP into a new writable folder first. Keep [Pi4-portable.txt](Pi4-portable.txt) next to the launcher. The ZIP contains a clean writable SD layer and an empty HostFS folder. On first start, choose **Yes** to download the 5.30 SD archive from RISC OS Open, or **No** to select a matching card.img or RISCOSPi.5.30.zip. Allow 3 GB free.')
    $guide=$guide.Replace('RISC OS 5.31 uses the same writable SD and [HostFS-531](HostFS-531) as the existing CPU launcher. The original 5.30 profile uses its separate SD and [HostFS](HostFS).',
        'RISC OS 5.31 uses a writable SD and [HostFS-531](HostFS-531) in the portable folder. Other ROMs can be imported.')
    $guide=$guide.Replace('**Use original** returns to the original Desktop location. The previous launchers still expect the original path.',
        '**Use default** checks beside Pi4.exe for card.img, then your original Desktop\Pi 4 Emu folder. You can also browse to the matching card.img when asked at first launch. The launcher verifies the original base before use.')
    if ($guide.Contains('Start-Pi4-CPU.cmd') -or $guide.Contains('[HostFS](HostFS)')) {throw 'Check portable guide links'}
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot "$target.md"),$guide)
}
$html=(ConvertFrom-Markdown -InputObject $guide).Html
$links=foreach ($m in [regex]::Matches($html,'<h2 id="([^"]+)">([^<]+)</h2>')) {
    '<a href="#'+$m.Groups[1].Value+'">'+$m.Groups[2].Value+'</a>'
}
if ($links.Count -lt 6 -or !$html.Contains('<table>')) {throw "Check guide headings or tables"}
$page=@"
<!doctype html>
<html lang="en-GB"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="light">
<title>Pi 4 for Windows Â· User guide</title>
<style>
*{box-sizing:border-box}html{scroll-padding-top:20px}
body{margin:0;background:#edf3f5;color:#172f44;font:16px/1.57 "Segoe UI",system-ui,sans-serif}
.layout{display:grid;grid-template-columns:240px minmax(0,1fr);margin:auto;max-width:1130px;min-height:100vh;background:#fff}
aside{background:#152a3d;color:#eaffff}nav{padding:38px 24px;position:sticky;top:0}
nav a{display:block;padding:10px 0;color:#e3edf4;text-decoration:none;border-top:1px solid #354f64}
nav a:hover,nav a:focus{color:#78f0d4}nav b{font-size:32px;display:block;line-height:1.3}
nav small{display:block;letter-spacing:.09em;color:#80e7d2;font-weight:650;margin:6px 0 32px}
main{min-width:0;padding:40px clamp(22px,5vw,64px) 80px}
h1,h2,h3{line-height:1.23;letter-spacing:-.018em}h1{font-size:2.2em;margin:0 0 22px}
h2{font-size:1.55em;margin-top:40px;border-top:1px solid #d3e2e4;padding-top:28px}
h3{color:#00685f;margin-top:32px}a{color:#006861;text-underline-offset:3px}p,li,td{overflow-wrap:anywhere}
li{margin-bottom:12px;padding-left:.25em}li::marker{color:#037166;font-weight:bold}
code{font: .9em/1.5 Consolas,monospace;background:#e9f3f3;padding:.08em .24em;border-radius:3px}
pre{overflow:auto;background:#142a3d;border-radius:6px;color:#ebfffa;padding:15px 19px}
pre code{background:none;padding:0;font-size:14px}
table{border-collapse:collapse;width:100%;text-align:left}td,th{padding:10px;border:1px solid #d7e4e8;vertical-align:top}
th{background:#eff4f7}td:first-child{width:23%;font-weight:600}
@media(max-width:770px){.layout{display:block}nav{padding:18px 22px}nav a{display:inline-block;border:0;margin-right:18px;padding:4px 0}nav small{margin:0 0 12px}main{padding:28px 20px}}
@media print{aside{display:none}.layout{display:block}main{padding:0}pre,code{white-space:pre-wrap;color:#152a3d;background:white}h2,h3{break-after:avoid}tr,pre{break-inside:avoid}}
</style></head><body>
<div class="layout"><aside><nav aria-label="Guide contents">
<b>Pi 4</b><small>RISC OS Â· WINDOWS</small>
$($links -join [Environment]::NewLine)
</nav></aside>
<main>$html</main></div></body></html>
"@
[IO.File]::WriteAllText((Join-Path $PSScriptRoot "$target.html"),$page)
Write-Output "Built $target.html"
