param([string]$Result)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
$disk=Get-Item -LiteralPath disk
if($disk.Parent.FullName -ne $bin -or $disk.LinkType){throw 'scope'}
$work=New-Item -ItemType Directory "$disk\holdout"
$src=New-Item -ItemType Directory "$work\payload"
$inputFiles=@(Get-ChildItem "$env:windir\System32","$env:windir\SysWOW64","$env:windir\Microsoft.NET\Framework64\v4.0.30319" -File -Filter '*.dll'|Where-Object {
    $_.Name -match '^(system\.|mscor|windows\.|microsoft\.|d3d|d2d|dx|shell|mshtml|ieframe|direct|twinui|explorer|edge|wmp|win32|combase|core|text|user32|kernel|ntdll|mf|vcruntime)' -and !$_.LinkType -and $_.Length -gt 128KB
}|Sort-Object FullName)
$index=0
$reader=$null
$buffer=[byte[]]::new(1MB)
$sizes=@((96MB+17),(32MB-1),(32MB+1),(53MB+4095),(47MB+511),(40MB+4097),(8MB-7))
try{
    foreach($i in 0..($sizes.Count-1)){
        $left=$sizes[$i]
        $dest=[IO.File]::Open("$src\$i.bin",'CreateNew','Write','None')
        try{
            while($left){
                if(!$reader){
                    if($index -ge $inputFiles.Count){throw 'insufficient system data'}
                    $reader=[IO.File]::OpenRead($inputFiles[$index].FullName)
                    ++$index
                }
                $n=$reader.Read($buffer,0,[Math]::Min([int]$left,$buffer.Length))
                if(!$n){$reader.Dispose();$reader=$null;continue}
                $dest.Write($buffer,0,$n)
                $left-=$n
            }
        }finally{$dest.Dispose()}
    }
}finally{if($reader){$reader.Dispose()}}
$arc="$work\windows.ast"
& "$bin\fw3.exe" compress $src.FullName --output $arc --threads 20
if($LASTEXITCODE){throw 'pack'}
$hash=(Get-FileHash $arc).Hash
"$index libraries $((Get-Item $arc).Length) bytes $hash"|Set-Content "$Result\second.txt" -Encoding ascii
Get-ChildItem $src -File|ForEach-Object {"$($_.Name) $($_.Length) $((Get-FileHash $_.FullName).Hash)"}|Add-Content "$Result\second.txt" -Encoding ascii
$report="$Result\second.csv"
'round,arm,ms,matched'|Set-Content $report -Encoding ascii
foreach($round in 1..4){
    $arms=if($round%2){169,183}else{183,169}
    foreach($arm in $arms){
        $dest="$work\check$round-$arm"
        $exe=if($arm -eq 169){"$bin\ref.exe"}else{"$bin\trial.exe"}
        $proc=[Diagnostics.Process]::new()
        $proc.StartInfo.FileName=$exe
        $proc.StartInfo.Arguments='extract "'+$arc+'" --output "'+$dest+'" --threads 20 --on-conflict fail'
        $proc.StartInfo.UseShellExecute=$false
        $proc.StartInfo.CreateNoWindow=$true
        $clock=[Diagnostics.Stopwatch]::StartNew()
        if(!$proc.Start()){throw 'start'}
        $proc.WaitForExit()
        $ms=$clock.Elapsed.TotalMilliseconds
        if($proc.ExitCode){throw 'restore'}
        $proc.Dispose()
        if(@(Get-ChildItem -LiteralPath $dest -File -Recurse).Count -ne $sizes.Count){throw 'count'}
        foreach($f in Get-ChildItem $src -File){
            $g=Get-Item "$dest\payload\$($f.Name)"
            if($g.Length -ne $f.Length -or $g.LastWriteTimeUtc.Ticks -ne $f.LastWriteTimeUtc.Ticks){throw 'metadata'}
            & "$env:windir\system32\fc.exe" /b $f.FullName $g.FullName |Out-Null
            if($LASTEXITCODE){throw 'content'}
        }
        "$round,$arm,$ms,$($sizes.Count)"|Add-Content $report -Encoding ascii
    }
}
if((Get-FileHash $arc).Hash -ne $hash){throw 'changed'}
Get-Content $report
