param([string]$Result,[switch]$Hold)
$ErrorActionPreference='Stop'
$homeDir=(Get-Location).Path
$out=New-Item -ItemType Directory 'verify'
$inputs=New-Item -ItemType Directory "$out\data"
$report="$homeDir\$Result\cli.csv"
'case,panel,size,version,round,bytes,pack_ms,unpack_ms'|Set-Content $report -Encoding ascii
$rows=@()
$groups=@(
    @{name='realText';root='INF';ext=@('.inf')},
    @{name='realKernel';root='System32\drivers';ext=@('.sys')},
    @{name='realManaged';root='assembly';ext=@('.dll')},

    @{name='realOther';root='Cursors';ext=@('.cur','.ani')}
)
foreach($g in $groups){
  $pool=@(Get-ChildItem -LiteralPath (Join-Path $env:SystemRoot $g.root) -File -Recurse -ErrorAction SilentlyContinue |Where-Object {$_.Extension -in $g.ext -and $_.Length -ge 96 -and $_.Length -lt 131072}|Sort-Object Name)
  $cap=[Math]::Min(20,$pool.Count)
  for($i=0;$i -lt $cap;$i++){
    $f=$pool[[int][Math]::Floor($pool.Count*($i+0.5)/$cap)]
    $rows+=@([pscustomobject]@{panel=$g.name;path=$f.FullName})
  }
}
if($rows.Count -lt 36){throw 'validation coverage'}
$tools=@('fw3.exe','short.exe')
$num=0
foreach($entry in $rows){
    $f=Get-Item -LiteralPath $entry.path
    $rounds=4
    for($run=0;$run -lt $rounds;$run++){
        foreach($j in 0..1){
            $idx=($num+$run+$j)%2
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
            $version=@(127,134)[$idx]
            $bytes=(Get-Item -LiteralPath $file).Length
            "$num,$($entry.panel),$($f.Length),$version,$run,$bytes,$enc,$dec"|Add-Content $report -Encoding ascii
        }
    }
    ++$num
}
'PASS'
