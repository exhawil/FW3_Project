param([string]$Result)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
$disk=New-Item -ItemType Directory 'edge'
if($disk.LinkType -or $disk.Parent.FullName -ne $bin){throw 'scope'}
$src=New-Item -ItemType Directory "$disk\sample"
$rand=[Random]::new(169)
$page=New-Object byte[] 32768
$rand.NextBytes($page)
$head="$src\0000.bin"
$stream=[IO.File]::Open($head,'CreateNew','Write','None')
try{
    foreach($i in 1..5120){$stream.Write($page,0,$page.Length)}
}finally{$stream.Dispose()}
$part=New-Item -ItemType Directory "$src\sub"
New-Item -ItemType Directory "$src\empty"|Out-Null
foreach($k in 1..164){
    $size=if(($k%13) -eq 0){0}else{$rand.Next(100,32769)}
    $data=New-Object byte[] $size
    $rand.NextBytes($data)
    [IO.File]::WriteAllBytes("$part\$k.bin",$data)
}
foreach($case in 'edge','beyond','far','few','under','aligned','odd','sector'){
    $n=switch($case){'edge'{160MB} 'beyond'{160MB+1} 'far'{193MB} 'few'{161MB} 'under'{80MB-1} 'aligned'{80MB} 'odd'{80MB+1} 'sector'{112MB+4095}}
    $threads=if($case -eq 'few'){4}else{20}
    $file=[IO.File]::Open($head,'Open','Write','None')
    try{$file.SetLength($n)}finally{$file.Dispose()}
    $a="$disk\$case.ast"
    & "$bin\fw3.exe" compress $src.FullName --output $a --threads 20 |Out-Null
    if($LASTEXITCODE){throw 'compress'}
    $dest="$disk\$case"
    & "$bin\trial.exe" extract $a --output $dest --threads $threads --on-conflict fail |Out-Null
    if($LASTEXITCODE){throw 'extract'}
    $out="$dest\sample"
    if(!(Test-Path "$out\empty") -or @(Get-ChildItem $out -File -Recurse).Count -ne 165){throw 'entries'}
    foreach($f in (Get-ChildItem -LiteralPath $src.FullName -File -Recurse)){
        $g=Get-Item -LiteralPath ($out+$f.FullName.Substring($src.FullName.Length))
        if($f.Length -ne $g.Length -or $f.LastWriteTimeUtc.Ticks -ne $g.LastWriteTimeUtc.Ticks){throw 'metadata'}
        if($f.Length -lt 65536){
            if([Convert]::ToBase64String([IO.File]::ReadAllBytes($f.FullName)) -cne [Convert]::ToBase64String([IO.File]::ReadAllBytes($g.FullName))){throw 'small'}
        }else{
            & "$env:windir\system32\fc.exe" /b $f.FullName $g.FullName |Out-Null
            if($LASTEXITCODE){throw 'large'}
        }
    }
    "$case bytes=$n threads=$threads exact=165"|Add-Content "$Result\edge.txt" -Encoding ascii
}
Get-Content "$Result\edge.txt"
