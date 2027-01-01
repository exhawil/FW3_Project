param([string]$Result,[switch]$Hold)
$ErrorActionPreference='Stop'
$homeDir=(Get-Location).Path
$out=New-Item -ItemType Directory 'verify'
$inputs=New-Item -ItemType Directory "$out\data"
$report="$homeDir\$Result\cli.csv"
'case,panel,size,version,round,bytes,pack_ms,unpack_ms'|Set-Content $report -Encoding ascii
$rows=@()
if($Hold){
    $panels=@(
      @{root='Microsoft.NET';ext=@('.dll','.exe');name='realNET'},
      @{root='System32\WindowsPowerShell';ext=@('.xml','.ps1','.psm1','.psd1','.ps1xml');name='realPS'},
      @{root='Web';ext=@('.png','.jpg','.jpeg');name='realPic'},
      @{root='Resources';ext=@('.png','.jpg','.jpeg','.msstyles','.theme');name='realTheme'}
    )
    foreach($panel in $panels){
        $pool=@(Get-ChildItem -LiteralPath (Join-Path $env:SystemRoot $panel.root) -Recurse -File -ErrorAction SilentlyContinue |Where-Object {$_.Extension -in $panel.ext -and $_.Length -ge 96 -and $_.Length -lt 131072} |Sort-Object Length)
        $cap=[Math]::Min($pool.Count,20)
        for($i=0;$i -lt $cap;$i++){
            $f=$pool[[int][Math]::Floor($i*$pool.Count/$cap)]
            $rows+=@([pscustomobject]@{panel=$panel.name;path=$f.FullName})
        }
    }
    if($rows.Count -lt 30){throw 'too few holdout files'}
}else{
$pool=Get-ChildItem -LiteralPath "$env:SystemRoot\SysWOW64" -File |Where-Object {$_.Extension -in '.exe','.dll','.xml','.ini','.txt' -and $_.Length -ge 4096 -and $_.Length -lt 131072}|Sort-Object Name
foreach($bin in 0,1){
    $a=@($pool|Where-Object {([int]($_.Length -ge 32768)) -eq $bin})
    if($a.Count -lt 15){throw 'short sample'}
    foreach($i in 0..14){
        $f=$a[[int][Math]::Floor($i*$a.Count/15)]
        $rows+=@([pscustomobject]@{panel="real$bin";path=$f.FullName})
    }
}
}
$rng=[Random]::new(173213)
if(!$Hold){foreach($n in 0,1,63,64,95,96,97,1024,4095,4096,32767,32768,65535,65536,131071,131072,131073,4194413){
    $data=[byte[]]::new($n)
    $rng.NextBytes($data)
    foreach($kind in 'random','mixed'){
        if($kind -eq 'mixed' -and $n -gt 2){[array]::Clear($data,1,[int]($n/2))}
        $s="$inputs\$kind$n.dat"
        [IO.File]::WriteAllBytes($s,$data)
        $rows+=@([pscustomobject]@{panel=$kind;path=$s})
    }
}
}
$tools=@('fw3.exe','short.exe','split.exe')
$num=0
foreach($entry in $rows){
    $f=Get-Item -LiteralPath $entry.path
    $rounds=if($entry.panel -like 'real*'){3}else{1}
    for($run=0;$run -lt $rounds;$run++){
        foreach($j in 0..2){
            $idx=($num+$run+$j)%3
            $tool=Join-Path $homeDir $tools[$idx]
            $name="c$num-$run-$idx"
            $file="$out\$name.ast"
            $timer=[Diagnostics.Stopwatch]::StartNew()
            & $tool compress $f.FullName --output $file | Out-Null
            $enc=$timer.Elapsed.TotalMilliseconds
            if($LASTEXITCODE){throw "$name encode $LASTEXITCODE"}
            $timer.Restart()
            & $tool extract $file --output $out.FullName | Out-Null
            $dec=$timer.Elapsed.TotalMilliseconds
            if($LASTEXITCODE){throw "$name decode $LASTEXITCODE"}
            $back=Get-Item -LiteralPath "$out\$name\$($f.Name)"
            if($f.LastWriteTimeUtc.Ticks -ne $back.LastWriteTimeUtc.Ticks -or $f.Length -ne $back.Length -or
               [Convert]::ToBase64String([IO.File]::ReadAllBytes($f.FullName)) -cne [Convert]::ToBase64String([IO.File]::ReadAllBytes($back.FullName))){throw "mismatch $name"}
            $version=@(127,132,133)[$idx];if($Hold -and $idx -eq 2){$version=134}
            $bytes=(Get-Item -LiteralPath $file).Length
            "$num,$($entry.panel),$($f.Length),$version,$run,$bytes,$enc,$dec"|Add-Content $report -Encoding ascii
        }
    }
    ++$num
}
'PASS'
