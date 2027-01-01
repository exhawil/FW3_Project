param([string]$Bench,[string]$Output)
$ErrorActionPreference='Stop'
$dll="$env:ProgramFiles/FW3 Compress/FW3Ast.dll"
if((Get-FileHash $dll).Hash -ne '4DB41EEFDCB7982A4FB3E1409EA184C65B4A0D133EEBAA44E23170A1C74DC557'){throw 'Duo'}
$known=@{}
foreach($r in Import-Csv (Join-Path $PSScriptRoot 'validation-files.csv')){$known[$r.sha256]=$true}
function Invoke-Panel([string]$name,[string]$base,[string]$extension){
    $scratch=Join-Path $Output "$name.bin"
    $limit=224MB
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
        if($bytes -lt 8MB){throw 'small panel'}
        "$name $count $bytes $((Get-FileHash $scratch).Hash)" |Add-Content -Encoding ascii "$Output/panels.txt"
        Measure-Stream $name $scratch
        if($name -ne 'hold-pdb'){[IO.File]::Move($scratch,(Join-Path $Output "$name.data"))}
    }finally{if(Test-Path -LiteralPath $scratch){Remove-Item -LiteralPath $scratch}}
}
function Measure-Stream([string]$name,[string]$scratch){
        foreach($n in 20,1){
            & $Bench $dll $scratch $n 4 '01' |Set-Content -LiteralPath "$Output/$name-$n.csv" -Encoding ascii
            if($LASTEXITCODE){throw 'bench'}
        }
}
$Output=(Resolve-Path -LiteralPath $Output).Path
$cab=Join-Path $Output 'hold-cab.data'
$sys=Join-Path $Output 'hold-drivers.data'
$mix=Join-Path $Output 'mixed.bin'
foreach($file in $cab,$sys,$mix){if(Test-Path -LiteralPath $file){throw 'new output required'}}
try{
    Invoke-Panel 'hold-cab' "$env:windir/System32" '*.cab'
    Invoke-Panel 'hold-drivers' "$env:windir/System32/DriverStore/FileRepository" '*.sys'
    Invoke-Panel 'hold-pdb' "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools" '*.pdb'
    # Independently chosen lengths. Alternate compressed and structured data,
    # keeping all bytes in their original order within each source.
    $rnd=[Random]::new(3301)
    $a=[IO.File]::OpenRead($cab)
    try{
        $b=[IO.File]::OpenRead($sys)
        try{
            $o=[IO.File]::Open($mix,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write)
            try{
                $buf=New-Object byte[] (6MB)
                while($a.Position -lt $a.Length -and $b.Position -lt $b.Length){
                    $n=$a.Read($buf,0,$rnd.Next(2MB,6MB));$o.Write($buf,0,$n)
                    $n=$b.Read($buf,0,$rnd.Next(128KB,768KB));$o.Write($buf,0,$n)
                }
            }finally{$o.Dispose()}
        }finally{$b.Dispose()}
    }finally{$a.Dispose()}
    "mixed $((Get-Item $mix).Length) $((Get-FileHash $mix).Hash)"|Add-Content -Encoding ascii "$Output/panels.txt"
    Measure-Stream 'mixed' $mix
}finally{
    foreach($file in $cab,$sys,$mix){if(Test-Path -LiteralPath $file){Remove-Item -LiteralPath $file}}
}
