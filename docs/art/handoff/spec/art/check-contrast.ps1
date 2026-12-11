# check-contrast.ps1 - WCAG contrast check for JiuJiView badges and UI tokens
#   Usage: powershell -NoProfile -ExecutionPolicy Bypass -File docs\art\check-contrast.ps1
#   Source of truth: docs\art\tokens.json
#   Threshold: 4.5:1 (WCAG 2.1 AA, body text level)
#   Read-only. Re-run after any color change instead of judging by eye.
#   NOTE: kept ASCII-only on purpose - Windows PowerShell 5.1 mis-parses
#         UTF-8 files without BOM. Chinese explanations live in 06-art doc.

$ErrorActionPreference = 'Stop'

function Get-Luminance([string]$hex) {
    $h = $hex.TrimStart('#')
    if ($h.Length -eq 8) { $h = $h.Substring(0, 6) }
    $r = [Convert]::ToInt32($h.Substring(0, 2), 16) / 255
    $g = [Convert]::ToInt32($h.Substring(2, 2), 16) / 255
    $b = [Convert]::ToInt32($h.Substring(4, 2), 16) / 255
    $lin = {
        param($c)
        if ($c -le 0.03928) { $c / 12.92 } else { [Math]::Pow((($c + 0.055) / 1.055), 2.4) }
    }
    return 0.2126 * (& $lin $r) + 0.7152 * (& $lin $g) + 0.0722 * (& $lin $b)
}

function Get-Contrast([string]$fg, [string]$bg) {
    $l1 = Get-Luminance $fg
    $l2 = Get-Luminance $bg
    if ($l2 -gt $l1) { $t = $l1; $l1 = $l2; $l2 = $t }
    return ($l1 + 0.05) / ($l2 + 0.05)
}

function Get-Verdict([double]$ratio) {
    if ($ratio -ge 4.5) { return 'AA' }
    if ($ratio -ge 3.0) { return 'AA-large' }
    return 'FAIL'
}

# ---- 1. Thumbnail badge palette currently shipping (roadmap s8.5 + Appendix A fix) ----
$badges = @(
    @{ Name = 'PS / PSB'; Fg = '#3FA9F5'; Bg = '#0B1B2B' },
    @{ Name = 'AI';       Fg = '#FF9A00'; Bg = '#2E1A00' },
    @{ Name = 'PDF';      Fg = '#FFFFFF'; Bg = '#B30B00' },
    @{ Name = 'EPS';      Fg = '#D8D8D8'; Bg = '#3A3A3A' },
    @{ Name = 'SVG';      Fg = '#FFCE7A'; Bg = '#8A4200' },
    @{ Name = 'ASE';      Fg = '#C79BFF'; Bg = '#2A1B3D' },
    @{ Name = 'SAI';      Fg = '#6FB8FF'; Bg = '#10233D' },
    @{ Name = 'FBX';      Fg = '#4FD1E0'; Bg = '#00313D' }
)

# ---- 1b. Historical value, kept only to prove why SVG was changed. Not shipping. ----
$historical = @(
    @{ Name = 'SVG (old)'; Fg = '#FFCE7A'; Bg = '#B45500' }
)

# ---- 2. UI tokens, dark / light ----
$ui = @(
    @{ Name = 'dark  text/primary   on bg/base';    Fg = '#E8E8EA'; Bg = '#1E1E20' },
    @{ Name = 'dark  text/primary   on bg/raised';  Fg = '#E8E8EA'; Bg = '#26262A' },
    @{ Name = 'dark  text/secondary on bg/raised';  Fg = '#A0A0A8'; Bg = '#26262A' },
    @{ Name = 'dark  text/secondary on bg/base';    Fg = '#A0A0A8'; Bg = '#1E1E20' },
    @{ Name = 'dark  accent/base    on bg/raised';  Fg = '#4FA8F0'; Bg = '#26262A' },
    @{ Name = 'dark  state/warn     on bg/raised';  Fg = '#F2C14E'; Bg = '#26262A' },
    @{ Name = 'dark  state/danger   on bg/raised';  Fg = '#FF6B6B'; Bg = '#26262A' },
    @{ Name = 'light text/primary   on bg/base';    Fg = '#1C1C1E'; Bg = '#F5F5F7' },
    @{ Name = 'light text/primary   on bg/raised';  Fg = '#1C1C1E'; Bg = '#FFFFFF' },
    @{ Name = 'light text/secondary on bg/raised';  Fg = '#5A5A62'; Bg = '#FFFFFF' },
    @{ Name = 'light text/secondary on bg/base';    Fg = '#5A5A62'; Bg = '#F5F5F7' },
    @{ Name = 'light accent/base    on bg/raised';  Fg = '#0B63B0'; Bg = '#FFFFFF' },
    @{ Name = 'light state/warn     on bg/raised';  Fg = '#8A5B00'; Bg = '#FFFFFF' },
    @{ Name = 'light state/danger   on bg/raised';  Fg = '#B3261E'; Bg = '#FFFFFF' }
)

$fail = 0

Write-Output ''
Write-Output '=== Thumbnail badges (shipping) ==='
foreach ($b in $badges) {
    $r = Get-Contrast $b.Fg $b.Bg
    $v = Get-Verdict $r
    if ($v -eq 'FAIL') { $fail++ }
    '{0,-10} {1} on {2}  {3,6:N2}:1  {4}' -f $b.Name, $b.Fg, $b.Bg, $r, $v
}

Write-Output ''
Write-Output '=== Historical reference (NOT shipping) ==='
foreach ($h in $historical) {
    $r = Get-Contrast $h.Fg $h.Bg
    '{0,-10} {1} on {2}  {3,6:N2}:1  {4}' -f $h.Name, $h.Fg, $h.Bg, $r, (Get-Verdict $r)
}

Write-Output ''
Write-Output '=== UI text tokens ==='
foreach ($u in $ui) {
    $r = Get-Contrast $u.Fg $u.Bg
    $v = Get-Verdict $r
    if ($v -eq 'FAIL') { $fail++ }
    '{0,-46} {1,6:N2}:1  {2}' -f $u.Name, $r, $v
}

Write-Output ''
Write-Output '=== Decorative: transparency checkerboard (AA does not apply) ==='
$band = 0
foreach ($d in @(
    @{ Name = 'dark  checker a vs b';  Fg = '#4A4A4E'; Bg = '#3A3A3C' },
    @{ Name = 'light checker a vs b';  Fg = '#C6C6CE'; Bg = '#DEDEE2' }
)) {
    $r = Get-Contrast $d.Fg $d.Bg
    $inBand = ($r -ge 1.2 -and $r -le 1.45)
    if (-not $inBand) { $band++ }
    '{0,-24} {1,5:N2}:1  target 1.2-1.45  {2}' -f $d.Name, $r, $(if ($inBand) { 'ok' } else { 'out-of-band' })
}
foreach ($d in @(
    @{ Name = 'dark  canvas vs checker';  Fg = '#3A3A3C'; Bg = '#202022' },
    @{ Name = 'light canvas vs checker';  Fg = '#DEDEE2'; Bg = '#ECECEE' }
)) {
    $r = Get-Contrast $d.Fg $d.Bg
    '{0,-24} {1,5:N2}:1  informational (frame border carries the edge)' -f $d.Name, $r
}

Write-Output ''
if ($fail -gt 0) {
    Write-Output ("RESULT: {0} pair(s) below 4.5:1 - must be fixed." -f $fail)
    exit 1
}
if ($band -gt 0) {
    Write-Output ("RESULT: text and badges pass AA; {0} checker pair(s) outside 1.2-1.45 band." -f $band)
    exit 2
}
Write-Output 'RESULT: all text and badge pairs >= 4.5:1 (WCAG AA); checkerboard in band.'
exit 0
