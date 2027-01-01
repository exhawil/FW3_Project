param([Parameter(Mandatory)][string]$OutputPath,[switch]$TextMix)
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
        Where-Object { $_.Length -ge 48KB -and $_.Length -le 4MB } |
        Sort-Object -Property @{Expression='Length';Descending=$true},FullName
    $n=0
    foreach($file in $pool){
        $sha=(Get-FileHash -LiteralPath $file.FullName).Hash
        if($seen[$sha]){continue}
        $seen[$sha]=$true
        [pscustomobject]@{file=$file.FullName;bytes=$file.Length;sha256=$sha;kind=$file.Extension.ToLowerInvariant()}
        if(++$n -eq 32){break}
    }
}
$kits="${env:ProgramFiles(x86)}/Windows Kits/10"
$files=@(
    Select-JointFiles "$env:windir/System32" '*.dll' $false
    Select-JointFiles "$kits/Lib" '*.lib' $true
    Select-JointFiles "$kits/Include" '*.h' $true
    if($TextMix){
        Select-JointFiles "$env:ProgramFiles/dotnet/sdk" '*.xml' $true
        Select-JointFiles "$env:ProgramFiles/dotnet/sdk" '*.json' $true
        Select-JointFiles "$env:ProgramFiles/nodejs" '*.js' $true
        Select-JointFiles "$env:ProgramFiles/PowerShell" '*.xml' $true
    }else{
        Select-JointFiles "$env:ProgramFiles/dotnet/packs" '*.xml' $true
        Select-JointFiles "$env:ProgramFiles/Git/mingw64/share/doc" '*.html' $true
    }
)
if(!$files.Count){throw 'No fresh inputs'}
$files|Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
