param([int]$Id)
$ErrorActionPreference='Stop'
$bin=(Get-Item .).FullName
if($bin -ne "$env:USERPROFILE\Documents\FW3 Data\FW3 Transfer\Received\Gen3D$Id" -or (Get-Item .).LinkType){throw 'scope'}
$root=New-Item -ItemType Directory edge
$src=New-Item -ItemType Directory "$root\budget"
$source=Get-Item disk\layout
if($root.Parent.FullName -ne $bin -or $root.LinkType -or $source.LinkType -or $source.Parent.LinkType){throw 'path'}
$log="$bin\ResultsGen3D$Id\boundary.txt"
foreach($i in 1..6){New-Item -ItemType Directory "$src\dir$i"|Out-Null}
Copy-Item "$source\0000.bin","$source\1100.bin" -Destination $src.FullName
foreach($i in 1..157){Copy-Item ("$source\"+$i.ToString('D4')+'.bin') -Destination $src.FullName}
foreach($n in 159,160,161){
    if($n -gt 159){Copy-Item ("$source\"+($n-2).ToString('D4')+'.bin') -Destination $src.FullName}
    if(@(Get-ChildItem $src -File).Count -ne $n){throw 'count'}
    foreach($arm in 'fw3','gate','trial'){
        $p=[Diagnostics.Process]::new()
        $p.StartInfo.FileName="$bin\$arm.exe"
        $p.StartInfo.Arguments='compress "'+$src.FullName+'" --output "'+$root+'\'+$arm+$n+'.ast" --threads 20'
        $p.StartInfo.UseShellExecute=$false
        $p.StartInfo.CreateNoWindow=$true
        $p.StartInfo.RedirectStandardError=$true
        $p.StartInfo.RedirectStandardInput=$true
        if(!$p.Start()){throw 'start'}
        if($arm -eq 'gate'){$p.StandardInput.WriteLine('G')}
        $p.StandardInput.Close()
        if(!$p.WaitForExit(30000)){throw 'timeout'}
        $message=$p.StandardError.ReadToEnd()
        if($p.ExitCode){throw $message}
        if($arm -eq 'gate'){
            $early=$message -match 'closed='
            if($early -ne ($n -gt 160)){throw "unexpected mode $n"}
        }
        $p.Dispose()
        if($arm -ne 'fw3'){
            & "$env:windir\system32\fc.exe" /b "$root\fw3$n.ast" "$root\$arm$n.ast"|Out-Null
            if($LASTEXITCODE){throw 'archive'}
        }
    }
    "files=$n dirs=6 earlyClose=$early gate_equal=1 trial_equal=1"|Add-Content $log -Encoding ascii
}
Get-Content $log
