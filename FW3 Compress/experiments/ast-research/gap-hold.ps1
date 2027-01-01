param([Parameter(Mandatory)][string]$OutputPath)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $OutputPath){throw 'Reuse the saved manifest'}
$seen=@{}
foreach($file in Get-ChildItem -Path "$PSScriptRoot/results" -Filter 'hold*.csv'){
    foreach($r in Import-Csv -LiteralPath $file.FullName){
        if($r.sha256){$seen[$r.sha256]=$true}
    }
}
function Select-JointFiles([string]$Root,[string]$Pattern,[bool]$Nested){
    if(!(Test-Path -LiteralPath $Root)){return}
    $pool=Get-ChildItem -LiteralPath $Root -File -Filter $Pattern -Recurse:$Nested |
        Where-Object { $_.Length -ge 4MB -and $_.Length -le 40MB } |
        Sort-Object -Property @{Expression='Length';Descending=$true},FullName
    $n=0
    foreach($file in $pool){
        $sha=(Get-FileHash -LiteralPath $file.FullName).Hash
        if($seen[$sha]){continue}
        $seen[$sha]=$true
        [pscustomobject]@{file=$file.FullName;bytes=$file.Length;sha256=$sha;kind=$file.Extension.ToLowerInvariant()}
        if(++$n -eq 10){break}
    }
}
$files=@(
    Select-JointFiles "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.vsix' $true
    Select-JointFiles "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.cab' $true
)
if(!$files.Count){throw 'No new packages'}
$files|Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
