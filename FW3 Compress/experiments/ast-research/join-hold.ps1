param([string]$OutputPath)
# Keep the usual exclusions. Take a separate panel of public development
# files that includes mostly printable input and smaller frame lengths.
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
function Select-TextSample([string]$Root,[string]$Pattern){
    if(!(Test-Path -LiteralPath $Root)){return}
    $n=0
    foreach($f in (Get-ChildItem -LiteralPath $Root -Filter $Pattern -File -Recurse |
        Where-Object {$_.Length -gt 80KB -and $_.Length -lt 8MB} |
        Sort-Object -Property @{Expression='Length';Descending=$true},FullName)){
        $h=(Get-FileHash -LiteralPath $f.FullName).Hash
        if($seen[$h]){continue}
        $seen[$h]=$true
        [pscustomobject]@{file=$f.FullName;bytes=$f.Length;sha256=$h}
        if(++$n -eq 8){break}
    }
}
$kit="${env:ProgramFiles(x86)}/Windows Kits/10/Include"
$sdk="$env:LOCALAPPDATA/Android/Sdk"
$panel=@(
    Select-TextSample $kit '*.idl'
    Select-TextSample $kit '*.h'
    Select-TextSample "$sdk/ndk" '*.h'
    Select-TextSample "$sdk/platforms" '*.xml'
    Select-TextSample "$env:ProgramFiles/dotnet" '*.xml'
    Select-TextSample "$env:ProgramFiles/Git" '*.html'
    Select-TextSample "$env:ProgramFiles/nodejs" '*.js'
    Select-TextSample "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC" '*.hpp'
)
if(!$panel){throw 'no text files'}
$panel|Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
