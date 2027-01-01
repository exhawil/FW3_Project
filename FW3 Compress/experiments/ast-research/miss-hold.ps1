param([string]$OutputPath)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $OutputPath){throw 'Use the existing manifest'}
$seen=@{}
Get-ChildItem "$PSScriptRoot/results/hold*.csv" |ForEach-Object {
    foreach($r in (Import-Csv $_.FullName)){if($r.sha256){$seen[$r.sha256]=$true}}
}
function Select-MissTextSample([string]$Root,[string]$Pattern){
    if(!(Test-Path -LiteralPath $Root)){return}
    $n=0
    foreach($f in (Get-ChildItem -LiteralPath $Root -Recurse -File -Filter $Pattern |
            Where-Object {$_.Length -gt 96KB -and $_.Length -le 4MB} |
            Sort-Object -Property @{Expression='Length';Descending=$true},FullName)){
        $sha=(Get-FileHash -LiteralPath $f.FullName).Hash
        if($seen[$sha]){continue}
        $seen[$sha]=$true
        [pscustomobject]@{file=$f.FullName;bytes=$f.Length;sha256=$sha}
        if(++$n -eq 24){break}
    }
}
$kits="${env:ProgramFiles(x86)}/Windows Kits/10/Include"
$files=@(
    Select-MissTextSample $kits '*.h'
    Select-MissTextSample $kits '*.idl'
    Select-MissTextSample "$env:ProgramFiles/dotnet/packs" '*.xml'
    Select-MissTextSample "$env:ProgramFiles/Git/mingw64/share/doc" '*.html'
    Select-MissTextSample "$env:ProgramFiles/nodejs/node_modules" '*.js'
    Select-MissTextSample "$env:LOCALAPPDATA/Android/Sdk/platforms" '*.xml'
    Select-MissTextSample "$env:LOCALAPPDATA/Android/Sdk/ndk" '*.h'
)
if(!$files.Count){throw 'No fresh inputs'}
$files |Export-Csv -LiteralPath $OutputPath -NoTypeInformation -Encoding utf8
