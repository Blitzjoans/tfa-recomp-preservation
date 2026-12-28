# The pages of the game's printed manual (src\game_manual.h) made from a PDF or from photographs, into game\MANUAL\<language>.
#
#   .\tools\manual_pages\manual_pages.ps1 manual.pdf -Language es
#   .\tools\manual_pages\manual_pages.ps1 D:\photos  -Language en      (a folder: its .jpg / .png, in the order of their names)
#
# -Language: en, fr, es, de or it. -Game: the game folder (the repository's by default). -Height: a page's largest height.
# Windows' own PDF reader does the work: nothing is downloaded.
param([Parameter(Mandatory = $true)][string]$Source, [ValidateSet('en', 'fr', 'es', 'de', 'it')][string]$Language = 'en', [string]$Game = '', [int]$Height = 2200)
$ErrorActionPreference = 'Stop'
# (what went wrong in one line, Windows' own words: the game's setup screen shows it)
trap { $e = $_.Exception; while ($e.InnerException) { $e = $e.InnerException }; Write-Host $e.Message.Trim(); exit 1 }
if (-not $Game) { $Game = Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'game' }
if (-not (Test-Path -LiteralPath $Game -PathType Container)) { throw "The game folder is not there: $Game" }
$Source = (Resolve-Path -LiteralPath $Source).ProviderPath
$to = Join-Path $Game "MANUAL\$Language"
if ((Test-Path -LiteralPath $to) -and (Get-ChildItem -LiteralPath $to -File)) { throw "There are pages already in $to. Move them away first." }
Add-Type -AssemblyName System.Drawing
$jpeg = [Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object { $_.MimeType -eq 'image/jpeg' }
$quality = New-Object Drawing.Imaging.EncoderParameters 1
$quality.Param[0] = New-Object Drawing.Imaging.EncoderParameter ([Drawing.Imaging.Encoder]::Quality, [long]88)
$script:made = 0
function Save-Page([Drawing.Image]$Picture) {
    # (a photograph's own word for how the camera was held)
    if ($Picture.PropertyIdList -contains 0x0112) {
        switch ($Picture.GetPropertyItem(0x0112).Value[0]) { 3 { $Picture.RotateFlip('Rotate180FlipNone') } 6 { $Picture.RotateFlip('Rotate90FlipNone') } 8 { $Picture.RotateFlip('Rotate270FlipNone') } }
    }
    $scale = [Math]::Min(1.0, $Height / $Picture.Height)
    $page = New-Object Drawing.Bitmap ([int]($Picture.Width * $scale)), ([int]($Picture.Height * $scale)), ([Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [Drawing.Graphics]::FromImage($page)
    $g.Clear([Drawing.Color]::White)
    $g.InterpolationMode = 'HighQualityBicubic'
    $g.PixelOffsetMode = 'HighQuality'
    $g.DrawImage($Picture, 0, 0, $page.Width, $page.Height)
    $g.Dispose()
    $script:made++
    $page.Save((Join-Path $to ('{0:00}.jpg' -f $script:made)), $jpeg, $quality)
    $page.Dispose()
}
New-Item -ItemType Directory -Force $to | Out-Null
if (Test-Path -LiteralPath $Source -PathType Container) {
    $files = Get-ChildItem -LiteralPath $Source -File | Where-Object { $_.Extension -match '^\.(jpe?g|png)$' } |
        Sort-Object { [regex]::Replace($_.Name.ToLowerInvariant(), '\d+', { param($n) $n.Value.PadLeft(12, '0') }) }
    foreach ($f in $files) { $picture = [Drawing.Image]::FromFile($f.FullName); Save-Page $picture; $picture.Dispose() }
}
else {
    Add-Type -AssemblyName System.Runtime.WindowsRuntime
    $null = [Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]
    $null = [Windows.Data.Pdf.PdfDocument, Windows.Data.Pdf, ContentType = WindowsRuntime]
    $null = [Windows.Storage.Streams.InMemoryRandomAccessStream, Windows.Storage.Streams, ContentType = WindowsRuntime]
    $asTask = [WindowsRuntimeSystemExtensions].GetMethods() | Where-Object { $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 }
    $ofResult = $asTask | Where-Object { $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' }
    $ofNothing = $asTask | Where-Object { $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncAction' }
    function Wait-Result($Operation, [Type]$Type) { $t = $ofResult.MakeGenericMethod($Type).Invoke($null, @($Operation)); $null = $t.Wait(-1); $t.Result }
    $file = Wait-Result ([Windows.Storage.StorageFile]::GetFileFromPathAsync($Source)) ([Windows.Storage.StorageFile])
    $pdf = Wait-Result ([Windows.Data.Pdf.PdfDocument]::LoadFromFileAsync($file)) ([Windows.Data.Pdf.PdfDocument])
    Write-Host "pages $($pdf.PageCount)"
    for ($i = 0; $i -lt $pdf.PageCount; $i++) {
        $page = $pdf.GetPage($i)
        $how = New-Object Windows.Data.Pdf.PdfPageRenderOptions
        $how.DestinationHeight = [uint32]$Height
        $stream = New-Object Windows.Storage.Streams.InMemoryRandomAccessStream
        $null = $ofNothing.Invoke($null, @($page.RenderToStreamAsync($stream, $how))).Wait(-1)
        $picture = [Drawing.Image]::FromStream([IO.WindowsRuntimeStreamExtensions]::AsStream($stream))
        Save-Page $picture
        $picture.Dispose(); $stream.Dispose(); $page.Dispose()
    }
}
if ($script:made -eq 0) { throw "No pages in $Source." }
Write-Host "$($script:made) pages in $to"
