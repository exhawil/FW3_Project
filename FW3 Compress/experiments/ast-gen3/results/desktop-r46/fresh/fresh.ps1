param([string]$Bench,[string]$Output)
$ErrorActionPreference='Stop'
$dll="$env:ProgramFiles/FW3 Compress/FW3Ast.dll"
if((Get-FileHash $dll).Hash -ne '4DB41EEFDCB7982A4FB3E1409EA184C65B4A0D133EEBAA44E23170A1C74DC557'){throw 'Duo'}
$known=@{}
foreach($r in Import-Csv (Join-Path $PSScriptRoot 'validation-files.csv')){$known[$r.sha256]=$true}
function Invoke-Panel([string]$name,[string]$base,[string]$extension){
    $scratch=Join-Path $Output "$name.bin"
    $limit=192MB
    $count=0
    $file=[IO.File]::Open($scratch,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
    try{
        try{
            $items=Get-ChildItem -LiteralPath $base -Recurse -File -Filter $extension |
                Where-Object { $_.Length -ge 4096 -and $_.Length -le 32MB -and !($_.Attributes -band [IO.FileAttributes]::ReparsePoint) } |
                Sort-Object FullName
            foreach($item in $items){
                if($file.Length+$item.Length -gt $limit){break}
                $digest=(Get-FileHash -LiteralPath $item.FullName).Hash
                if($known.ContainsKey($digest)){continue}
                $known[$digest]=$true
                $src=[IO.File]::OpenRead($item.FullName)
                try{$src.CopyTo($file)}finally{$src.Dispose()}
                $count++
            }
        }finally{$file.Dispose()}
        $bytes=(Get-Item $scratch).Length
        if($bytes -lt 8MB){throw 'small panel'}
        "$name $count $bytes $((Get-FileHash $scratch).Hash)" |Add-Content -Encoding ascii "$Output/panels.txt"
        foreach($n in 20,1){
            & $Bench $dll $scratch $n 4 FKTU |Set-Content -LiteralPath "$Output/$name-$n.csv" -Encoding ascii
            if($LASTEXITCODE){throw 'bench'}
        }
    }finally{Remove-Item -LiteralPath $scratch}
}
Invoke-Panel 'fresh-kit' "${env:ProgramFiles(x86)}/Windows Kits/10/Lib/10.0.26100.0" '*.lib'
Invoke-Panel 'fresh-tools' "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC" '*.dll'
Invoke-Panel 'fresh-sdk' "$env:ProgramFiles/dotnet/sdk" '*.dll'