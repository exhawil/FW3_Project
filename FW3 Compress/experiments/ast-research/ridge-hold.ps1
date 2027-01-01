param([string]$OutputPath,[switch]$Large)
$ErrorActionPreference='Stop'
$seen=@{}
$tag=[System.IO.Path]::GetFileNameWithoutExtension($OutputPath)
Get-ChildItem "$PSScriptRoot/results/hold*.csv" |Where-Object BaseName -ne $tag |ForEach-Object {
    foreach($entry in (Import-Csv $_.FullName)){
        if($entry.sha256){$seen[$entry.sha256]=$true}
    }
}
function Select-RidgeSample([string]$Root,[string]$Pattern,[long]$Limit=0){
    if(!(Test-Path -LiteralPath $Root)){return}
    $n=0
    $total=0
    foreach($f in (Get-ChildItem -LiteralPath $Root -Recurse -Filter $Pattern -File |
            Where-Object {if($Large){$_.Length -ge 16MB -and $_.Length -lt 128MB}
                          else{$_.Length -ge 512KB -and $_.Length -lt 16MB}} | Sort-Object FullName)){
        if($Limit -and ($total+$f.Length -gt $Limit)){continue}
        $h=(Get-FileHash -LiteralPath $f.FullName).Hash
        if($seen[$h]){continue}
        $seen[$h]=$true
        $total+=$f.Length
        [pscustomobject]@{file=$f.FullName;bytes=$f.Length;sha256=$h}
        if(++$n -eq 16){break}
    }
}
$files=@(
    if($Large){
        Select-RidgeSample "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.vsix' 384MB
        Select-RidgeSample "$env:LOCALAPPDATA/Android/Sdk" '*.jar' 192MB
    }else{
    Select-RidgeSample "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.vsix'
    Select-RidgeSample "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.cab'
    Select-RidgeSample "$env:ProgramFiles/dotnet" '*.nupkg'
    Select-RidgeSample "$env:LOCALAPPDATA/Android/Sdk" '*.jar'
    }
)
if(!$files.Count){throw 'No new samples'}
$files|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
