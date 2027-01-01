param([string]$OutputPath)
$ErrorActionPreference='Stop'
$seen=@{}
$tag=[System.IO.Path]::GetFileNameWithoutExtension($OutputPath)
Get-ChildItem "$PSScriptRoot/results/hold*.csv" |Where-Object BaseName -ne $tag|ForEach-Object {
    foreach($entry in (Import-Csv $_.FullName)){if($entry.sha256){$seen[$entry.sha256]=$true}}
}
function Select-OrbitSample([string]$Root,[string]$Pattern,[bool]$Deep){
    $n=0
    foreach($f in (Get-ChildItem -LiteralPath $Root -Recurse:$Deep -Filter $Pattern -File |
            Where-Object {$_.Length -gt 400KB -and $_.Length -lt 12MB} | Sort-Object FullName)){
        $h=(Get-FileHash -LiteralPath $f.FullName).Hash
        if($seen[$h]){continue}
        $seen[$h]=$true
        [pscustomobject]@{file=$f.FullName;bytes=$f.Length;sha256=$h}
        if(++$n -eq 12){break}
    }
}
$files=@(
    Select-OrbitSample "$env:WINDIR/System32" '*.dll' $false
    Select-OrbitSample "$env:ProgramFiles/dotnet" '*.xml' $true
    Select-OrbitSample "${env:ProgramFiles(x86)}/Windows Kits/10/Include" '*.h' $true
    Select-OrbitSample "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC" '*.lib' $true
)
$files|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
