param([string]$Baseline="..\AST948Bench1231\Baseline")
$ErrorActionPreference='Stop'
$origin=(Get-Location).Path
$base=(Get-Item -LiteralPath $Baseline).FullName
$work=New-Item -ItemType Directory 'validation'
$exe=Join-Path $origin 'fw3.exe'
function Invoke-Archive([string[]]$Options){
    $t=[Diagnostics.Stopwatch]::StartNew()
    & $exe @Options | Out-Null
    if($LASTEXITCODE){throw "$Options failed ($LASTEXITCODE)"}
    "$($Options[0]) $($Options[1]) $($t.ElapsedMilliseconds) ms"
}
function Compare-Tree([string]$a,[string]$b){
    $files=@(Get-ChildItem -LiteralPath $a -File -Recurse -Force)
    if($files.Count -ne @(Get-ChildItem -LiteralPath $b -File -Recurse -Force).Count){throw 'file count'}
    foreach($f in $files){
        $g=Get-Item -LiteralPath ($b+$f.FullName.Substring($a.Length))
        if($g.Length -ne $f.Length -or $g.LastWriteTimeUtc.Ticks -ne $f.LastWriteTimeUtc.Ticks){throw "stat $g"}
        if($f.Length -lt 131072){
            if([Convert]::ToBase64String([IO.File]::ReadAllBytes($f.FullName)) -cne [Convert]::ToBase64String([IO.File]::ReadAllBytes($g.FullName))){throw "data $g"}
        }else{
            & "$env:windir\system32\fc.exe" /b $f.FullName $g.FullName | Out-Null
            if($LASTEXITCODE){throw "data $g"}
        }
    }
    "$($files.Count) files byte-identical and times match"
}
function Test-Rejection([string]$path){
    $proc=Start-Process -FilePath $exe -ArgumentList "test $path" -NoNewWindow -PassThru -Wait -RedirectStandardError "$($work.FullName)\rejected.txt"
    if($proc.ExitCode -ne 1 -and $proc.ExitCode -ne 2){throw "rejection code $($proc.ExitCode)"}
    "Rejected $path ($($proc.ExitCode))"
}
Set-Location $work.FullName
& $exe --help | Select-Object -First 2
$small=(New-Item -ItemType Directory 'sample').FullName
New-Item -ItemType Directory 'sample\sub','sample\empty'|Out-Null
[IO.File]::WriteAllText("$small\sub\pick.txt",'abc'*200000)
[IO.File]::WriteAllText("$small\zero",'')
[IO.File]::WriteAllText(("$small\"+[char]0xD55C+'.txt'),'small')
Invoke-Archive @('compress','sample','--output','mixed.ast','--threads','1')
Invoke-Archive @('list','mixed.ast','--json')
Invoke-Archive @('test','mixed.ast')
Invoke-Archive @('extract','mixed.ast','--output','all')
Compare-Tree $small "$($work.FullName)\all\sample"
if(!(Test-Path 'all\sample\empty' -PathType Container)){throw 'empty folder'}
Invoke-Archive @('extract','mixed.ast','--output','one','--include','sample/sub/pick.txt')
if(!(Test-Path 'one\sample\sub\pick.txt') -or @(Get-ChildItem one -Recurse -File).Count -ne 1){throw 'selection'}
Compare-Tree "$small\sub" "$($work.FullName)\one\sample\sub"
Invoke-Archive @('compress','sample\zero','--output','zero.ast')
Invoke-Archive @('extract','zero.ast','--output','emptytest')
if((Get-Item 'emptytest\zero\zero').Length){throw 'nonempty'}
Invoke-Archive @('compress','sample','--output','mixed.zip')
Invoke-Archive @('test','mixed.zip')
Invoke-Archive @('extract','mixed.zip','--output','zip')
Compare-Tree $small "$($work.FullName)\zip\sample"
$original=[IO.File]::ReadAllBytes("$($work.FullName)\mixed.ast")
if($original[6] -ne 3){throw 'version'}
foreach($i in 6,49,100,($original.Length-1)){
    $buf=$original.Clone()
    $buf[$i]=$buf[$i] -bxor 1
    [IO.File]::WriteAllBytes("$($work.FullName)\bad$i.ast",$buf)
    Test-Rejection "bad$i.ast"
}
[IO.File]::WriteAllBytes("$($work.FullName)\short.ast",[byte[]]$original[0..60])
Test-Rejection 'short.ast'
# Check the new small packet and the boundaries of the resident route.
$cases=(New-Item -ItemType Directory 'cases').FullName
foreach($size in 95,96,131071,131072,4194303,4194304,8388609,83886080,83886081){
    $dir=(New-Item -ItemType Directory "$cases\size$size").FullName
    $bytes=[byte[]]::new($size)
    $bytes[0]=7
    if($size -ge 131072){
        [Random]::new($size).NextBytes($bytes)
        if($size -eq 8388609){[Array]::Clear($bytes,12345,32768)}
    }
    [IO.File]::WriteAllBytes("$dir\data.bin",$bytes)
    $bytes=$null
    Invoke-Archive @('compress',$dir,'--output',"size$size.ast",'--threads','20')
    if($size -eq 8388609){
        Invoke-Archive @('compress',$dir,'--output','control.ast','--threads','1')
        & "$env:windir\system32\fc.exe" /b "size$size.ast" control.ast | Out-Null
        if($LASTEXITCODE){throw 'serial and parallel packet mismatch'}
        'Displaced Direct packet matches serial archive'
    }
    if($size -eq 131071){
        $wire=[IO.File]::ReadAllBytes("$($work.FullName)\size$size.ast")
        if($wire.Length -ge 4096 -or $wire[91] -ne 9){throw 'expected Short record'}
    }
    Invoke-Archive @('test',"size$size.ast",'--threads','1')
    Invoke-Archive @('extract',"size$size.ast",'--output',"verify$size",'--threads','20')
    Compare-Tree $dir "$($work.FullName)\verify$size\size$size"
}
foreach($name in '02-medium','01-easy','03-hard','04-random'){
    $source=Join-Path $base $name
    $path="$name.ast"
    Invoke-Archive @('compress',$source,'--output',$path,'--threads','20')
    "$name $((Get-Item $path).Length) archive bytes"
    Invoke-Archive @('list',$path,'--json')
    Invoke-Archive @('test',$path,'--threads','20')
    Invoke-Archive @('extract',$path,'--output','restored','--threads','20')
    Compare-Tree $source "$($work.FullName)\restored\$name"
    foreach($target in 'restored',$path){
        $item=Get-Item -LiteralPath $target
        if($item.FullName -ne (Join-Path $work.FullName $target) -or $item.LinkType){throw 'scratch path'}
        if(!$item.PSIsContainer){Remove-Item -LiteralPath $item.FullName;continue}
        $children=Get-ChildItem -LiteralPath $item.FullName -Recurse -Force
        foreach($child in $children){if($child.LinkType -or !$child.FullName.StartsWith($item.FullName+'\')){throw 'link'}}
        foreach($child in $children){if(!$child.PSIsContainer){[IO.File]::Delete($child.FullName)}}
        foreach($child in ($children|Where-Object PSIsContainer|Sort-Object FullName -Descending)){[IO.Directory]::Delete($child.FullName)}
        [IO.Directory]::Delete($item.FullName)
    }
}
'PASS'
