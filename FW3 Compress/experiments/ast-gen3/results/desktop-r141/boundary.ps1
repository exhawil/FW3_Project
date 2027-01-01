param([string]$Result)
$ErrorActionPreference='Stop'
$base=(Get-Location).Path
$disk=New-Item -ItemType Directory disk
if($disk.LinkType -or $disk.Parent.FullName -ne $base){throw 'root'}
$root=$disk.FullName
$seed=(New-Item -ItemType Directory "$root\sample").FullName
$stream=[Random]::new(130339)
$buf=[byte[]]::new(1MB)
$stream.NextBytes($buf)
function Write-Sample([string]$Path,[long]$Count){
    $f=[IO.File]::Open($Path,'CreateNew','Write','None')
    try{
        while($Count){
            $n=[int][Math]::Min([long]$buf.Length,$Count)
            $f.Write($buf,0,$n)
            $Count-=$n
        }
    }finally{$f.Dispose()}
}
Write-Sample "$seed\000-first" (72MB-1024)
Write-Sample "$seed\001-cross" 65536
Write-Sample "$seed\002-fill" (8MB-64512)
Write-Sample "$seed\003-empty" 0
Write-Sample "$seed\004-body" 93MB
foreach($dir in 'alpha','beta','gamma','delta'){
    $sub=New-Item -ItemType Directory "$seed\$dir"
    foreach($i in 0..279){
        $n=if($i%13){$stream.Next(1,131073)}else{0}
        Write-Sample "$($sub.FullName)\$i.bin" $n
    }
}
$arc="$root\sample.ast"
& "$base\test134.exe" compress $seed --output $arc --threads 20
if($LASTEXITCODE){throw 'pack'}
$report="$Result\boundary.csv"
'arm,threads,ms,verified'|Set-Content $report -Encoding ascii
foreach($case in '143-4','134-20','143-20'){
    $arm,$workers=$case.Split('-')
    $dest="$root\$case"
    $watch=[Diagnostics.Stopwatch]::StartNew()
    & "$base\test$arm.exe" extract $arc --output $dest --threads $workers --on-conflict fail
    $ms=$watch.Elapsed.TotalMilliseconds
    if($LASTEXITCODE){throw 'extract'}
    & "$base\match1125.exe" $seed "$dest\sample"
    if($LASTEXITCODE){throw 'compare'}
    "$arm,$workers,$ms,1125"|Add-Content $report -Encoding ascii
}
Get-Content $report
