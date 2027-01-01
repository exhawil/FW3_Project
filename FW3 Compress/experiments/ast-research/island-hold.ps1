param([Parameter(Mandatory)][string]$OutputPath,[switch]$Packages)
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
        Where-Object { $_.Length -ge 128KB -and $_.Length -le 4MB } |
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
if($Packages){
    $files=@(
        Select-JointFiles "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.vsix' $true
        Select-JointFiles "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.cab' $true
        Select-JointFiles "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.zip' $true
    )
}else{
$files=@(
    Select-JointFiles "$env:windir/Web" '*.jpg' $true
    Select-JointFiles "$env:LOCALAPPDATA/Android/Sdk" '*.jar' $true
    Select-JointFiles "$env:LOCALAPPDATA/Android/Sdk" '*.zip' $true
    Select-JointFiles "$env:ProgramFiles/Google/Chrome/Application" '*.pak' $true
    Select-JointFiles "${env:ProgramFiles(x86)}/Microsoft/Edge/Application" '*.pak' $true
    Select-JointFiles "$env:ProgramFiles/Microsoft Office" '*.cab' $true
    Select-JointFiles "$env:ProgramFiles/dotnet" '*.nupkg' $true
)
}
if(!$files.Count){throw 'No fresh inputs'}
$files|Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
