param([string]$Out)
$ErrorActionPreference='Stop'
$seen=@{}
foreach($entry in Import-Csv "$PSScriptRoot/exclude.csv"){$seen[$entry.sha256]=$true}
'bytes,sha256'|Set-Content "$Out/sources.csv" -Encoding ascii
$path=Join-Path $PSScriptRoot 'hold.bin'
$dst=[IO.File]::Open($path,'CreateNew','Write')
try{
    try{
        foreach($file in Get-ChildItem -LiteralPath "$env:windir\assembly\NativeImages_v4.0.30319_64" -Filter '*.ni.dll' -File -Recurse | Sort-Object Name,Length,FullName){
            if($file.Length -lt 65536 -or $file.Length -gt 16MB -or ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)){continue}
            $hash=(Get-FileHash -LiteralPath $file.FullName).Hash
            if($seen.ContainsKey($hash)){continue}
            $seen[$hash]=$true
            $stream=[IO.File]::OpenRead($file.FullName)
            try{$stream.CopyTo($dst)}finally{$stream.Dispose()}
            "$($file.Length),$hash"|Add-Content -LiteralPath "$Out/sources.csv" -Encoding ascii
            if($dst.Length -ge 256MB){break}
        }
        if($dst.Length -lt 32MB){throw 'short input'}
    }finally{$dst.Dispose()}
    foreach($n in 1,20){
        foreach($idx in 0,1){
            $a,$b='control.dll','route.dll'
            if($idx){$a,$b=$b,$a}
            & .\paired87.exe "$env:ProgramFiles\FW3 Compress\FW3Ast.dll" $a $b $path $n 6 |Set-Content "$Out/07-native-$n-$idx.csv" -Encoding ascii
            if($LASTEXITCODE){throw 'round trip'}
        }
    }
}finally{Remove-Item -LiteralPath $path}
