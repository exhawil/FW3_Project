param([string]$OutputPath)
$ErrorActionPreference='Stop'
$seen=@{}
foreach($list in (Get-ChildItem "$PSScriptRoot/results/hold*.csv" -File)){
    if($list.FullName -eq $OutputPath){throw "Replay the existing manifest"}
    foreach($r in (Import-Csv -LiteralPath $list.FullName)){if($r.sha256){$seen[$r.sha256]=$true}}
}
function Select-BalanceGroup([string]$kind,[string[]]$roots,[string[]]$extensions){
    $sum=0L
    foreach($directory in $roots){
        if(!(Test-Path -LiteralPath $directory)){continue}
        foreach($f in (Get-ChildItem -LiteralPath $directory -Recurse -File |
            Where-Object {$_.Extension -in $extensions -and $_.Length -ge 128KB -and $_.Length -le 40MB} |
            Sort-Object FullName)){
            $sha=(Get-FileHash -LiteralPath $f.FullName).Hash
            if($seen[$sha]){continue}
            $seen[$sha]=$true
            [pscustomobject]@{kind=$kind;file=$f.FullName;bytes=$f.Length;sha256=$sha}
            $sum+=$f.Length
            if($sum -ge 120MB){return}
        }
    }
}
$android="$env:LOCALAPPDATA/Android/Sdk"
$dotnet="$env:ProgramFiles/dotnet"
$kits="${env:ProgramFiles(x86)}/Windows Kits/10"
$vs="${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools"
$files=@(
    Select-BalanceGroup 'native' @("$android/ndk","$dotnet/sdk","$kits/Lib") @('.lib','.a','.dll','.exe')
    Select-BalanceGroup 'text' @("$android/ndk","$dotnet/packs","$kits/Include","$vs/VC/Tools") @('.xml','.h','.hpp','.inc','.txt','.js')
    Select-BalanceGroup 'packed' @("$android/platforms","$android/build-tools","$android/cmdline-tools","$dotnet/templates","$dotnet/sdk","$vs","$kits") @('.zip','.jar','.nupkg','.apk','.vsix','.cab','.msi','.png')
)
$files |Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
