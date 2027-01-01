param([string]$OutputPath)
$ErrorActionPreference='Stop'
$seen=@{}
Get-ChildItem "$PSScriptRoot/results/hold*.csv" |Where-Object BaseName -ne hold1312|ForEach-Object {
    foreach($entry in (Import-Csv $_.FullName)){if($entry.sha256){$seen[$entry.sha256]=$true}}
}
function Select-BorderSample([string]$Root,[string]$Pattern,[bool]$Deep){
    $n=0
    foreach($f in (Get-ChildItem -LiteralPath $Root -Recurse:$Deep -Filter $Pattern -File |
            Where-Object {$_.Length -gt 2MB -and $_.Length -lt 12MB} | Sort-Object FullName)){
        $h=(Get-FileHash -LiteralPath $f.FullName).Hash
        if($seen[$h]){continue}
        $seen[$h]=$true
        [pscustomobject]@{file=$f.FullName;bytes=$f.Length;sha256=$h}
        if(++$n -eq 4){break}
    }
}
$files=@(
    Select-BorderSample "$env:WINDIR/System32" '*.dll' $false
    Select-BorderSample "$env:ProgramFiles/dotnet/packs" '*.xml' $true
    Select-BorderSample "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC" '*.lib' $true
)
$files|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
