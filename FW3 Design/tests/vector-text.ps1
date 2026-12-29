#requires -Version 7.0
param([string]$Cli = "$PSScriptRoot/../build/Release/fw3design-cli.exe")
$ErrorActionPreference = 'Stop'
function Assert-Vector($ok, $message) { if (!$ok) { throw $message } }
function Assert-Rejected($inputDoc, [string[]]$arguments) {
    $result = $inputDoc | & $Cli @arguments 2>$null
    Assert-Vector ($LASTEXITCODE -ne 0 -and !$result) "Expected rejection: $arguments"
}
$blank = & $Cli new
$holes = $blank | & $Cli vector-text - O8 100 80 160 90
$glyph = ($holes | ConvertFrom-Json).shapes[0]
Assert-Vector ($glyph.contours.Count -eq 5 -and $glyph.fillRule -eq 'even-odd') 'O and 8 counters'
$words = "설비 A-08 · Ø 45`n감속기 (정면)"
$outline = $blank | & $Cli vector-text - $words 150 90 250 120 --bold
$glyph = ($outline | ConvertFrom-Json).shapes[0]
Assert-Vector ($glyph.type -eq 'compound' -and !$glyph.text -and $glyph.contours.Count -gt 20) 'multiline bold'
Assert-Rejected $blank @('vector-text','-','   ',100,100,100,100)
Assert-Rejected $blank @('vector-text','-',('a'*241),100,100,100,100)
$doc = $blank | & $Cli add - quadrilateral 20 20 220 | & $Cli text - 1 '한글 A8'
$doc = $doc | & $Cli console - 't 22 r d' 1 | & $Cli console - 'rr 30' 1
$doc = $doc | & $Cli add - ellipse 300 110 160 | & $Cli text - 2 'O8'
$doc = $doc | & $Cli console - 'rr w' 2
$locked = $doc | & $Cli lock - 2 on
Assert-Rejected $locked @('outline-text','-',1,2)
Assert-Rejected $doc @('outline-text','-',1,1)
$paths = $doc | & $Cli outline-text - 2 1
$tv = $doc | & $Cli console - tv 1 2
Assert-Vector (($paths -join '') -ceq ($tv -join '')) 'console and CLI differ'
$s = ($paths | ConvertFrom-Json).shapes
Assert-Vector ($s.Count -eq 4 -and !($s | Where-Object text)) 'multiselect'
foreach ($i in 0,2) {
    Assert-Vector ($s[$i+1].type -eq 'compound' -and $s[$i].componentId -and
        $s[$i].componentId -eq $s[$i+1].componentId) 'group order'
}
$raw = $holes -join "`n"
foreach ($bad in '1000001, 0.0','-1000001, 0.0','0.0','0.0, 1.0, 2.0') {
    Assert-Rejected ($raw -replace '\[\[\[[^\]]+\]',("[[[" + $bad + "]")) @('read','-')
}
$alternate = $raw.Replace(', ', ',')
$roundTrip = $alternate | & $Cli read -
Assert-Vector (($roundTrip -join "`n") -ceq $raw) 'JSON whitespace'
$temp = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
try {
    $paths | & $Cli write - "$temp.fw3design" >$null
    $again = & $Cli read "$temp.fw3design"
    Assert-Vector (($again -join '') -ceq ($paths -join '')) 'save/reopen'
    & $Cli pdf "$temp.fw3design" "$temp.pdf" --fit-objects
    $pdf = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$temp.pdf"))
    Assert-Vector ($pdf.Contains('f*') -and !$pdf.Contains('/Image')) 'vector PDF'
} finally {
    Remove-Item -LiteralPath "$temp.fw3design","$temp.pdf" -ErrorAction SilentlyContinue
}
'Vector lettering checks passed.'
