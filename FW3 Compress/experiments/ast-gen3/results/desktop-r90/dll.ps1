# Build a single independent byte stream for io-pairs, in its 1,000-part layout.
param([string]$Results)
$ErrorActionPreference='Stop'
$panel=(New-Item -ItemType Directory -Path (Join-Path $PSScriptRoot 'dll-panel')).FullName
$seen=@{}
foreach($r in Import-Csv "$PSScriptRoot/validation-files.csv"){$seen[$r.sha256]=$true}
$pieces=[Collections.Generic.List[string]]::new()
$buf=[byte[]]::new(610000)
$at=0
try{
    foreach($file in Get-ChildItem -LiteralPath "$env:windir\System32" -Filter '*.dll' -File | Sort-Object Name){
        if($file.Length -lt 65536 -or $file.Length -gt 16MB -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){continue}
        $digest=(Get-FileHash -LiteralPath $file.FullName).Hash
        if($seen.ContainsKey($digest)){continue}
        $seen[$digest]=$true
        $stream=[IO.File]::OpenRead($file.FullName)
        try{
            while($pieces.Count -lt 1000){
                $n=$stream.Read($buf,$at,$buf.Length-$at)
                if(!$n){break}
                $at+=$n
                if($at -eq $buf.Length){
                    $piece=Join-Path $panel ('{0:D4}.bin' -f $pieces.Count)
                    $dst=[IO.File]::Open($piece,'CreateNew','Write')
                    $pieces.Add($piece)
                    try{$dst.Write($buf,0,$at)}finally{$dst.Dispose()}
                    $at=0
                }
            }
            "$($file.Name),$digest,$($stream.Position)"|Add-Content -Encoding ascii -LiteralPath "$Results/sources.csv"
        }finally{$stream.Dispose()}
        if($pieces.Count -eq 1000){break}
    }
    if($pieces.Count -ne 1000){throw 'short panel'}
    foreach($idx in 0,1){
        $a,$b='control.dll','route.dll'
        if($idx){$a,$b=$b,$a}
        & .\paired87.exe "$env:ProgramFiles\FW3 Compress\FW3Ast.dll" $a $b $panel 20 8 |Set-Content "$Results/05-dll-20-$idx.csv" -Encoding ascii
        if($LASTEXITCODE){throw 'round trip'}
    }
}finally{
    foreach($piece in $pieces){Remove-Item -LiteralPath $piece}
    [IO.Directory]::Delete($panel)
}
