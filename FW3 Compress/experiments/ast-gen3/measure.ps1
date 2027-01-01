# Run on the measurement machine. Build artifacts can be staged separately.
param([Parameter(Mandatory)][string]$Bin,
      [Parameter(Mandatory)][string]$Baseline,
      [Parameter(Mandatory)][string]$Out,
      [string]$Validation)
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path $Out
$dll="$env:ProgramFiles/FW3 Compress/FW3Ast.dll"
if((Get-FileHash $dll).Hash -ne '4DB41EEFDCB7982A4FB3E1409EA184C65B4A0D133EEBAA44E23170A1C74DC557'){
    throw 'Reference DLL has changed'
}
$exe=Join-Path $Bin bench.exe
$panels=@('synth','04-random','03-hard','01-easy','02-medium')
if($Validation){$panels+=@('hold-Fonts','hold-System32')}
foreach($p in $panels){
    $from=if($p -eq 'synth'){'synth'}elseif($p -like 'hold-*'){Join-Path $Validation $p}else{Join-Path $Baseline $p}
    foreach($n in 1,20){
        $csv=Join-Path $dir.FullName "$p-$n.csv"
        & $exe $dll $from $n 4 9F |Set-Content -LiteralPath $csv -Encoding ascii
        if($LASTEXITCODE){throw "round trip failed $p $n"}
    }
}
