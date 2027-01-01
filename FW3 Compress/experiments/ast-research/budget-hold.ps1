param([string]$OutputPath)
$ErrorActionPreference="Stop"
$seen=@{}
Get-ChildItem "$PSScriptRoot/results/hold*.csv" | Where-Object BaseName -ne hold1303 | ForEach-Object {
    foreach($row in (Import-Csv $_.FullName)){if($row.sha256){$seen[$row.sha256]=$true}}
}
$roots=@("$env:ProgramFiles/dotnet","$env:ProgramData/Microsoft/VisualStudio/Packages")
$manifest=foreach($base in $roots){
    $packages=$base -eq $roots[0]
    $pattern=if($packages){"*.nupkg"}else{"payload.vsix"}
    $floor=if($packages){1MB}else{6MB}
    $count=0
    foreach($item in (Get-ChildItem $base -Filter $pattern -File -Recurse | Where-Object {$_.Length -gt $floor -and $_.Length -lt 18MB} | Sort-Object FullName)){
        $hash=(Get-FileHash -LiteralPath $item.FullName).Hash
        if($seen[$hash]){continue}
        $seen[$hash]=$true
        [pscustomobject]@{file=$item.FullName;bytes=$item.Length;sha256=$hash}
        if(++$count -eq 10){break}
    }
}
$manifest|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
