# ui_preview.ps1 - renders every XenonFin screen at 640x480 from theme.ini
# with mock data, for PC review before deploying. Own artwork only: posters
# are procedural rectangles, never copied from dashboard/Netflix assets.
[CmdletBinding()]
param([string]$OutDir = 'docs\ui_preview')

$ErrorActionPreference = 'Stop'
trap { Write-Host "TRAP: $($_.Exception.Message)"; Write-Host $_.ScriptStackTrace; break }
Add-Type -AssemblyName System.Drawing
$repo = Split-Path -Parent $PSScriptRoot
Set-Location $repo
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$iniPath = 'XenonFin\src\ui\theme.ini'
$fontDir = 'docs\ui_assets\fonts'

$T = @{}
$section = ''
foreach ($raw in Get-Content $iniPath) {
    $line = $raw.Trim()
    if ($line -eq '' -or $line.StartsWith(';') -or $line.StartsWith('#')) { continue }
    if ($line.StartsWith('[') -and $line.EndsWith(']')) { $section = $line.Substring(1, $line.Length - 2); continue }
    $i = $line.IndexOf('=')
    if ($i -gt 0) { $T[$section + '.' + $line.Substring(0, $i).Trim()] = $line.Substring($i + 1).Trim() }
}
function C([string]$key) {
    $h = $T[$key]
    return [System.Drawing.Color]::FromArgb([Convert]::ToInt32($h.Substring(0,2),16),
                                           [Convert]::ToInt32($h.Substring(2,2),16),
                                           [Convert]::ToInt32($h.Substring(4,2),16),
                                           [Convert]::ToInt32($h.Substring(6,2),16))
}
function F([string]$key) { try { [double]::Parse($T[$key], [System.Globalization.CultureInfo]::InvariantCulture) } catch { throw "F failed on $key = '$($T[$key])'" } }
function I([string]$key) { try { [int][double]::Parse($T[$key], [System.Globalization.CultureInfo]::InvariantCulture) } catch { throw "I failed on $key = '$($T[$key])'" } }
$W = I 'meta.reference_width'; $H = I 'meta.reference_height'
function X([double]$v) { [int]($v * $W) }
function Y([double]$v) { [int]($v * $H) }

$pfc = New-Object System.Drawing.Text.PrivateFontCollection
foreach ($f in 'Lato-Regular.ttf','Lato-Light.ttf','Lato-Bold.ttf') { $pfc.AddFontFile((Join-Path $fontDir $f)) }
function Font([int]$size, [int]$face) {
    $style = if ($face -eq 1) { [System.Drawing.FontStyle]::Bold } else { [System.Drawing.FontStyle]::Regular }
    return New-Object System.Drawing.Font($pfc.Families[0], $size, $style, [System.Drawing.GraphicsUnit]::Pixel)
}
$fHead = Font (I 'font.heading') 2
$fPanel = Font (I 'font.panel_title') 0
$fRow = Font (I 'font.row_title') 0
$fSub = Font (I 'font.row_subtitle') 0
$fLeg = Font (I 'font.legend') 0
$fInfo = Font (I 'font.info') 0
$fButton = Font (I 'font.button_label') 1

function NewCanvas($w, $h) {
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    return @{ bmp = $bmp; g = $g }
}
function Grad($g, $x, $y, $w, $h, $c1, $c2) {
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.Point($x,$y)),
        (New-Object System.Drawing.Point($x,($y+$h))), $c1, $c2)
    $g.FillRectangle($brush, $x, $y, $w, $h)
    $brush.Dispose()
}
function RoundPath($x,$y,$w,$h,$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x,$y,$d,$d,180,90)
    $p.AddArc(($x+$w-$d),$y,$d,$d,270,90)
    $p.AddArc(($x+$w-$d),($y+$h-$d),$d,$d,0,90)
    $p.AddArc($x,($y+$h-$d),$d,$d,90,90)
    $p.CloseFigure()
    return $p
}
function RoundRect($g,$x,$y,$w,$h,$r,$fill,$border,$bw) {
    $p = RoundPath $x $y $w $h $r
    if ($fill) {
        if ($fill -is [System.Drawing.Brush]) { $g.FillPath($fill, $p) }
        else { $g.FillPath((New-Object System.Drawing.SolidBrush $fill), $p) }
    }
    if ($border -and $bw -gt 0) { $g.DrawPath((New-Object System.Drawing.Pen -ArgumentList @($border,$bw)), $p) }
    $p.Dispose()
}
function Text($g,$text,$x,$y,$font,$color,[System.Drawing.StringAlignment]$align = [System.Drawing.StringAlignment]::Near) {
    $brush = New-Object System.Drawing.SolidBrush $color
    $fmt = New-Object System.Drawing.StringFormat
    $fmt.Alignment = $align
    $width = [Math]::Max(20, $W - $x - 8)
    $g.DrawString($text, $font, $brush, (New-Object System.Drawing.RectangleF($x,$y,$width,40)), $fmt)
    $brush.Dispose(); $fmt.Dispose()
}
function ShadowText($g,$text,$x,$y,$font,$color) {
    Text $g $text ($x+1) ($y+1) $font ([System.Drawing.Color]::FromArgb(140,0,0,0))
    Text $g $text $x $y $font $color
}
function Background($g) {
    Grad $g 0 0 $W $H (C 'palette.bg_top') (C 'palette.bg_bottom')
    $fy = Y (F 'palette.bg_floor_start')
    $fh = $H - $fy
    Grad $g 0 $fy $W $fh (C 'palette.bg_bottom') (C 'palette.bg_floor')
}
function Sphere($g) {
    $x = X (F 'aspect.4x3.sphere_x'); $y = Y (F 'aspect.4x3.sphere_y')
    $w = X (F 'aspect.4x3.sphere_w'); $h = Y (F 'aspect.4x3.sphere_h')
    $g.DrawEllipse((New-Object System.Drawing.Pen -ArgumentList @([System.Drawing.Color]::FromArgb(90,255,255,255),1)), $x-6, $y+$h-5, $w+12, 8)
    $g.DrawEllipse((New-Object System.Drawing.Pen -ArgumentList @([System.Drawing.Color]::FromArgb(60,255,255,255),1)), $x-12, $y+$h-3, $w+24, 11)
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush((New-Object System.Drawing.Point($x,$y)),(New-Object System.Drawing.Point($x,($y+$h))),[System.Drawing.Color]::FromArgb(255,210,225,235),[System.Drawing.Color]::FromArgb(255,100,120,130))
    $g.FillEllipse($brush,$x,$y,$w,$h)
    $brush.Dispose()
    $g.DrawEllipse((New-Object System.Drawing.Pen -ArgumentList @([System.Drawing.Color]::FromArgb(180,255,255,255),1)),$x,$y,$w,$h)
    $g.DrawArc((New-Object System.Drawing.Pen -ArgumentList @([System.Drawing.Color]::FromArgb(120,255,255,255),2)),$x+2,$y+2,$w-4,$h-4,200,140)
}
function Legend($g, [string[]]$items) {
    $x = X (F 'aspect.4x3.footer_x'); $y = Y (F 'aspect.4x3.footer_y')
    $d = Y (F 'aspect.4x3.footer_button_d')
    $cols = @([System.Drawing.Color]::FromArgb(255,120,190,60),[System.Drawing.Color]::FromArgb(255,200,60,60),
              [System.Drawing.Color]::FromArgb(255,60,130,210),[System.Drawing.Color]::FromArgb(255,230,200,60))
    for ($i=0; $i -lt $items.Count; $i++) {
        RoundRect $g $x $y $d $d ($d/2) $cols[$i%$cols.Count] $null 0
        Text $g ($items[$i].Substring(0,1)) ($x+3) ($y+1) (Font 11 1) ([System.Drawing.Color]::White)
        Text $g ($items[$i].Substring(2)) ($x+$d+5) ($y+1) $fLeg (C 'palette.text_primary')
        $x += $d + 10 + ($items[$i].Length * 7)
    }
}
function Panel($g,$x,$y,$w,$h,[string]$title) {
    RoundRect $g ($x+4) ($y+4) $w $h 4 (C 'palette.panel_shadow') $null 0
    RoundRect $g $x $y $w $h 4 (C 'palette.panel_bottom') (C 'palette.panel_border') 1
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush((New-Object System.Drawing.Point($x,$y)),(New-Object System.Drawing.Point($x,($y+24))),(C 'palette.panel_top'),[System.Drawing.Color]::FromArgb(0,0,0,0))
    $g.FillRectangle($brush,$x,$y,$w,24); $brush.Dispose()
    ShadowText $g $title ($x+12) ($y+10) $fPanel (C 'palette.text_primary')
}
function SelRow($g,$x,$y,$w,$h) {
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush((New-Object System.Drawing.Point($x,$y)),(New-Object System.Drawing.Point($x,($y+$h))),(C 'palette.select_top'),(C 'palette.select_bottom'))
    RoundRect $g $x $y $w $h 4 $brush (C 'palette.select_edge') 2
    $g.FillRectangle((New-Object System.Drawing.SolidBrush (C 'palette.select_gloss')),$x+2,$y+2,$w-4,($h/2)-2)
    $brush.Dispose()
}
function Thumb($g,$x,$y,$w,$h,[string]$label,[System.Drawing.Color]$col) {
    RoundRect $g $x $y $w $h 3 $col (C 'palette.panel_border') 1
    Text $g $label ($x+4) ($y+($h/2)-8) $fSub ([System.Drawing.Color]::White)
}
function Save($canvas,[string]$name) {
    $path = Join-Path $OutDir $name
    $canvas.bmp.Save($path,[System.Drawing.Imaging.ImageFormat]::Png)
    Write-Host "wrote $path"
    $canvas.g.Dispose(); $canvas.bmp.Dispose()
}

# ---- HOME ----
$c = NewCanvas $W $H; $g = $c.g; Background $g
$stackX = X (F 'aspect.4x3.home_stack_x')
ShadowText $g 'Movies' $stackX (Y (F 'aspect.4x3.home_movies_y')) (Font 14 0) (C 'palette.text_disabled')
ShadowText $g 'Recently Added' $stackX (Y (F 'aspect.4x3.home_recent_y')) (Font 20 0) (C 'palette.text_secondary')
ShadowText $g 'Continue Watching' $stackX (Y (F 'aspect.4x3.home_continue_y')) $fHead (C 'palette.text_primary')
Text $g 'XENONFIN v0.1' 0 (Y (F 'aspect.4x3.version_y')) (Font 18 1) (C 'palette.text_primary') ([System.Drawing.StringAlignment]::Far)
$titles = @('SAMPLE SHOW','HARBOUR TOWN','THE VALLEY','LAST FLIGHT','QUIET ROOM')
$cols = @([System.Drawing.Color]::FromArgb(255,150,30,40),[System.Drawing.Color]::FromArgb(255,120,105,80),
          [System.Drawing.Color]::FromArgb(255,60,130,190),[System.Drawing.Color]::FromArgb(255,150,60,40),
          [System.Drawing.Color]::FromArgb(255,90,50,70))
$cy = Y (F 'aspect.4x3.carousel_center_y')
for ($i=0; $i -lt 5; $i++) {
    $cw = X (F "aspect.4x3.card_w_$i"); $ch = Y (F "aspect.4x3.card_h_$i")
    $cx = X (F "aspect.4x3.card_x_$i"); $top = $cy - [int]($ch/2)
    $dim = if ($i -eq 0) { 0 } else { ($i-1)*18 }
    $col = [System.Drawing.Color]::FromArgb(255,[Math]::Max(0,[int]$cols[$i].R-$dim),[Math]::Max(0,[int]$cols[$i].G-$dim),[Math]::Max(0,[int]$cols[$i].B-$dim))
    RoundRect $g $cx $top $cw $ch (Y (F 'aspect.4x3.card_radius')) $col $null 0
    Text $g $titles[$i] ($cx+8) ($top+12) (Font 17 1) ([System.Drawing.Color]::White)
    if ($i -le 3) {
        $ph = Y (F 'aspect.4x3.card_progress_h'); $ins = X (F 'aspect.4x3.card_progress_inset')
        RoundRect $g ($cx+$ins) ($top+$ch-$ph-6) ($cw-2*$ins) $ph 3 (C 'palette.bar_track') $null 0
        RoundRect $g ($cx+$ins) ($top+$ch-$ph-6) ([int](($cw-2*$ins)*((4-$i)/5.0))) $ph 3 (C 'palette.bar_fill') $null 0
    }
}
Text $g '1 of 11 | Sample Show | Season 1 | Episode 4 | 18+' (X (F 'aspect.4x3.header_x')) (Y (F 'aspect.4x3.home_info_y')) $fInfo (C 'palette.text_secondary')
Legend $g @('A Select','B Back','Y Play')
Sphere $g
Save $c 'home.png'

# ---- SERIES ----
$c = NewCanvas $W $H; $g = $c.g; Background $g
ShadowText $g 'Sample Show' (X (F 'aspect.4x3.heading_x')) (Y (F 'aspect.4x3.heading_y')) $fHead (C 'palette.text_primary')
$lx=X (F 'aspect.4x3.panel_left_x'); $ly=Y (F 'aspect.4x3.panel_left_y'); $lw=X (F 'aspect.4x3.panel_left_w'); $lh=Y (F 'aspect.4x3.panel_left_h')
Panel $g $lx $ly $lw $lh 'Seasons'
$rh=Y (F 'aspect.4x3.panel_row_h')
SelRow $g ($lx+8) ($ly+40) ($lw-16) ($rh-6)
Thumb $g ($lx+12) ($ly+42) (X (F 'aspect.4x3.thumb_w')*0.6) ($rh-10) 'S1' ([System.Drawing.Color]::FromArgb(255,140,35,45))
Text $g 'Season 1' ($lx+70) ($ly+48) $fRow (C 'palette.text_primary')
Text $g '5 episodes' ($lx+70) ($ly+70) $fSub (C 'palette.text_secondary')
foreach ($n in 2..4) {
    Thumb $g ($lx+12) ($ly+42+$rh*$n) (X (F 'aspect.4x3.thumb_w')*0.6) ($rh-10) "S$n" ([System.Drawing.Color]::FromArgb(255,70,80,90))
    Text $g "Season $n" ($lx+70) ($ly+48+$rh*$n) $fRow (C 'palette.text_primary')
}
$rx=X (F 'aspect.4x3.panel_right_x'); $ry=Y (F 'aspect.4x3.panel_right_y'); $rw=X (F 'aspect.4x3.panel_right_w'); $rh2=Y (F 'aspect.4x3.panel_right_h')
Panel $g $rx $ry $rw $rh2 'Series details'
Thumb $g ($rx+10) ($ry+38) 70 100 'POSTER' ([System.Drawing.Color]::FromArgb(255,150,30,40))
Text $g 'Sample Show' ($rx+90) ($ry+44) $fRow (C 'palette.text_primary')
Text $g 'Irish crime drama' ($rx+90) ($ry+66) $fSub (C 'palette.text_secondary')
Text $g 'Resume S1 E4' ($rx+90) ($ry+96) $fSub (C 'palette.text_primary')
Text $g 'Play from start' ($rx+90) ($ry+116) $fSub (C 'palette.text_secondary')
Text $g 'Mark all watched' ($rx+90) ($ry+136) $fSub (C 'palette.text_secondary')
Text $g '1 of 2' (X (F 'aspect.4x3.footer_x')) (Y (F 'aspect.4x3.page_y')) $fSub (C 'palette.text_secondary')
Legend $g @('A Select','B Back','Y Play')
Sphere $g
Save $c 'series.png'

# ---- EPISODES ----
$c = NewCanvas $W $H; $g = $c.g; Background $g
ShadowText $g 'Season 1' (X (F 'aspect.4x3.heading_x')) (Y (F 'aspect.4x3.heading_y')) $fHead (C 'palette.text_primary')
Panel $g $lx $ly $lw $lh 'Episodes'
$erh=Y (F 'aspect.4x3.ep_row_h')
for ($e=1; $e -le 4; $e++) {
    $yy=$ly+38+($e-1)*$erh
    if ($e -eq 4) { SelRow $g ($lx+8) $yy ($lw-16) ($erh-6) }
    Thumb $g ($lx+12) ($yy+4) (X (F 'aspect.4x3.ep_thumb_w')) ($erh-12) "E$e" ([System.Drawing.Color]::FromArgb(255,80,95,110))
    Text $g "E$e  -  Episode $e" ($lx + (X (F 'aspect.4x3.ep_thumb_w')) + 24) ($yy+12) $fRow (C 'palette.text_primary')
    Text $g '48 min   |   Watched' ($lx + (X (F 'aspect.4x3.ep_thumb_w')) + 24) ($yy+34) $fSub (C 'palette.text_secondary')
    if ($e -eq 1) {
        RoundRect $g ($lx + (X (F 'aspect.4x3.ep_thumb_w')) + 24) ($yy+52) 180 5 2 (C 'palette.bar_track') $null 0
        RoundRect $g ($lx + (X (F 'aspect.4x3.ep_thumb_w')) + 24) ($yy+52) 60 5 2 (C 'palette.bar_fill') $null 0
    }
}
Panel $g $rx $ry $rw $rh2 'Episode details'
Text $g 'Episode 4' ($rx+12) ($ry+40) $fRow (C 'palette.text_primary')
Text $g 'Aired 2014   |   TV-18' ($rx+12) ($ry+64) $fSub (C 'palette.text_secondary')
Text $g '48 min  |  H.264 6 Mbps' ($rx+12) ($ry+88) $fSub (C 'palette.text_secondary')
Text $g 'Audio: English 5.1' ($rx+12) ($ry+112) $fSub (C 'palette.text_secondary')
Text $g 'Subs: English' ($rx+12) ($ry+136) $fSub (C 'palette.text_secondary')
Text $g '4 of 5' (X (F 'aspect.4x3.footer_x')) (Y (F 'aspect.4x3.page_y')) $fSub (C 'palette.text_secondary')
Legend $g @('A Select','B Back','Y Play')
Sphere $g
Save $c 'episodes.png'

# ---- PLAYBACK CONTROLS ----
$c = NewCanvas $W $H; $g = $c.g
Grad $g 0 0 $W $H ([System.Drawing.Color]::FromArgb(255,20,28,36)) ([System.Drawing.Color]::FromArgb(255,8,12,16))
Text $g 'SAMPLE SHOW  S1 E4' 24 22 $fPanel (C 'palette.text_primary')
$py=Y (F 'aspect.4x3.progress_y'); $ph=F 'aspect.4x3.progress_h'
RoundRect $g 32 $py ($W-64) $ph 3 (C 'palette.bar_track') $null 0
RoundRect $g 32 $py ([int](($W-64)*0.42)) $ph 3 (C 'palette.bar_fill') $null 0
Text $g '20:14 / 48:00' 32 ($py-20) $fInfo (C 'palette.text_secondary')
$by=Y (F 'aspect.4x3.controls_y'); $bh=Y (F 'aspect.4x3.controls_h')
$bx=X (F 'aspect.4x3.controls_inset'); $bw=$W-2*$bx
RoundRect $g $bx $by $bw $bh (F 'aspect.4x3.controls_radius') (C 'palette.black_80') (C 'palette.button_border') 2
$icons=@('||','|<','<<','[]','>>','>|','[=]','o))','...','(i)')
$labels=@('Pause','Previous chapter','Rewind 30s','Stop','Fast-forward 30s','Next chapter','Chapters','Audio','More','Info')
$bwid=I 'aspect.4x3.button_w'; $bhgt=I 'aspect.4x3.button_h'; $gap=I 'aspect.4x3.button_gap'
$startx=$bx+(($bw-(10*$bwid+9*$gap))/2)
for ($i=0; $i -lt 10; $i++) {
    $xx=[int]($startx+$i*($bwid+$gap)); $yy=[int]($by+($bh-$bhgt)/2)
    if ($i -eq 1) {
        RoundRect $g $xx $yy $bwid $bhgt (F 'aspect.4x3.button_radius') (C 'palette.button_focus') (C 'palette.select_edge') 2
        Text $g $icons[$i] ($xx+12) ($yy+10) $fButton (C 'palette.button_focus_icon')
    } else {
        RoundRect $g $xx $yy $bwid $bhgt (F 'aspect.4x3.button_radius') (C 'palette.button_bottom') (C 'palette.button_border') 2
        Text $g $icons[$i] ($xx+12) ($yy+10) $fButton (C 'palette.button_icon')
    }
}
RoundRect $g ($startx+40) ($by+$bh+4) 200 (F 'aspect.4x3.label_tab_h') 12 (C 'palette.black_80') (C 'palette.button_border') 1
Text $g $labels[1] ($startx+56) ($by+$bh+10) $fButton (C 'palette.text_primary')
Save $c 'playback.png'

# ---- SETTINGS ----
$c = NewCanvas $W $H; $g = $c.g; Background $g
ShadowText $g 'Settings' (X (F 'aspect.4x3.heading_x')) (Y (F 'aspect.4x3.heading_y')) $fHead (C 'palette.text_primary')
Panel $g $lx $ly $lw $lh 'Playback'
$opts=@('Quality     High 6 Mbps 640x480','Audio       English 5.1','Subtitles   Off','Display     Calibrate safe area','A/V sync    0 ms','Autoplay next  On')
for ($i=0; $i -lt $opts.Count; $i++) {
    $yy=$ly+40+$i*$rh
    if ($i -eq 0) { SelRow $g ($lx+8) $yy ($lw-16) ($rh-6) }
    Text $g $opts[$i] ($lx+20) ($yy+16) $fRow (C 'palette.text_primary')
}
Panel $g $rx $ry $rw $rh2 'About'
Text $g 'XenonFin v0.1' ($rx+12) ($ry+40) $fRow (C 'palette.text_primary')
Text $g 'Server 12.3.0' ($rx+12) ($ry+64) $fSub (C 'palette.text_secondary')
Text $g 'Xbox 360 / XDK 21256' ($rx+12) ($ry+88) $fSub (C 'palette.text_secondary')
Text $g 'GPLv3 engine + our UI' ($rx+12) ($ry+112) $fSub (C 'palette.text_secondary')
Legend $g @('A Select','B Back','Y Reset')
Sphere $g
Save $c 'settings.png'

Write-Host 'UI preview complete'
