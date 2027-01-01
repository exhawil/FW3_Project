param([string]$Bench,[string]$Output,[switch]$Fast,[switch]$Sparse)
$ErrorActionPreference='Stop'
$dll="$env:ProgramFiles/FW3 Compress/FW3Ast.dll"
if((Get-FileHash $dll).Hash -ne '4DB41EEFDCB7982A4FB3E1409EA184C65B4A0D133EEBAA44E23170A1C74DC557'){throw 'Duo'}
$known=@{}
foreach($r in Import-Csv (Join-Path $PSScriptRoot 'validation-files.csv')){$known[$r.sha256]=$true}
function Invoke-Panel([string]$name,[string]$base,[string]$extension){
    $scratch=Join-Path $Output "$name.bin"
    $limit=160MB
    $count=0
    $file=[IO.File]::Open($scratch,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
    try{
        try{
            $items=Get-ChildItem -LiteralPath $base -Recurse -File -Filter $extension -ErrorAction SilentlyContinue |
                Where-Object { $_.Length -ge 4096 -and $_.Length -le 128MB -and !($_.Attributes -band [IO.FileAttributes]::ReparsePoint) } |
                Sort-Object FullName
            foreach($item in $items){
                if($file.Length+$item.Length -gt $limit){continue}
                $digest=(Get-FileHash -LiteralPath $item.FullName).Hash
                if($known.ContainsKey($digest)){continue}
                $known[$digest]=$true
                $src=[IO.File]::OpenRead($item.FullName)
                try{$src.CopyTo($file)}finally{$src.Dispose()}
                $count++
            }
        }finally{$file.Dispose()}
        $bytes=(Get-Item $scratch).Length
        if($bytes -lt 4MB){"$name skipped $bytes" |Add-Content -Encoding ascii "$Output/panels.txt";return}
        "$name $count $bytes $((Get-FileHash $scratch).Hash)" |Add-Content -Encoding ascii "$Output/panels.txt"
        Measure-Stream $name $scratch
    }finally{if(Test-Path -LiteralPath $scratch){Remove-Item -LiteralPath $scratch}}
}
function Measure-Stream([string]$name,[string]$scratch){
        foreach($n in 20,1){
            $arms=if($Sparse){'456'}elseif($Fast){'034'}else{'012'}
            & $Bench $dll $scratch $n 6 $arms |Set-Content -LiteralPath "$Output/$name-$n.csv" -Encoding ascii
            if($LASTEXITCODE){throw 'bench'}
        }
}
$Output=(Resolve-Path -LiteralPath $Output).Path
if($Sparse){
    Invoke-Panel 'dotnet-packages' "$env:ProgramFiles/dotnet" '*.nupkg'
    Invoke-Panel 'studio-packages' "$env:ProgramData/Microsoft/VisualStudio/Packages" '*.vsix'
    Invoke-Panel 'kit-archives' "${env:ProgramFiles(x86)}/Windows Kits/10" '*.zip'
    Invoke-Panel 'windows-media' "$env:windir/Web" '*.jpg'
    Invoke-Panel 'system-cabs' "$env:windir/System32" '*.cab'
    return
}
if($Fast){
    Invoke-Panel 'edge-pak' "${env:ProgramFiles(x86)}/Microsoft/Edge/Application" '*.pak'
    Invoke-Panel 'kit-xml' "${env:ProgramFiles(x86)}/Windows Kits/10" '*.xml'
    Invoke-Panel 'locale-mui' "$env:windir/System32" '*.mui'
    Invoke-Panel 'sdk-json' "$env:ProgramFiles/dotnet/sdk" '*.json'
    Invoke-Panel 'studio-xml' "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools" '*.xml'
    return
}
Invoke-Panel 'dotnet-xml' "$env:ProgramFiles/dotnet/packs" '*.xml'
Invoke-Panel 'edge-pak' "${env:ProgramFiles(x86)}/Microsoft/Edge/Application" '*.pak'
Invoke-Panel 'driver-dll' "$env:windir/System32/DriverStore/FileRepository" '*.dll'
Invoke-Panel 'studio-js' "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools" '*.js'
Invoke-Panel 'windows-xml' "$env:windir/System32" '*.xml'
