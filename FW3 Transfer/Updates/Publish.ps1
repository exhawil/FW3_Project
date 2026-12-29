#Requires -Version 5.1
[CmdletBinding(DefaultParameterSetName='Selected')]
param(
    [Parameter(Position=0,Mandatory,ParameterSetName='Selected')][string[]]$App,
    [Parameter(Mandatory,ParameterSetName='All')][switch]$All,
    [Parameter(Mandatory,ParameterSetName='Renew')][switch]$Renew,
    [switch]$Plan,
    [string]$Target='hawil@192.168.1.153',
    [securestring]$SudoPassword
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
if ($Target -notmatch '^[a-z_][a-z0-9_-]*@192\.168\.1\.153$') { throw 'Expected user@192.168.1.153' }
$root=(Resolve-Path "$PSScriptRoot/../..").Path
$sshOptions=@('-o','StrictHostKeyChecking=yes','-o','ConnectTimeout=8')
$products=[ordered]@{}
foreach ($line in Get-Content "$PSScriptRoot/apps.inc") {
    if ($line -notmatch '^\s*\{"(FW3\w+)", L"([^"]+)", L"([^"]+)"\},$') { throw 'Invalid product list' }
    $id=$Matches[1]
    $products[$id]=@{ Id=$id; Name=$Matches[2]; Upgrade=$Matches[3]; Folder=($id -replace '^FW3','FW3 ' -replace 'NexusServer','Nexus Server') }
}
$selected=@()
foreach ($item in $App) {
    $id='FW3'+(($item -replace '\s','') -replace '^FW3','')
    if (!$products.Contains($id)) { throw "Unknown app '$item'. Choices: $($products.Keys -join ', ')" }
    $selected+=$id
}

function Get-SourceVersion($product) {
    $src=Join-Path $root $product.Folder
    $wxs=Get-Content -Raw "$src/installer.wxs"
    $version=$null
    if ($wxs -match '<Package\b[^>]*\bVersion="(\d+\.\d+\.\d+)"') { $version=$Matches[1] }
    if (Test-Path "$src/CMakeLists.txt") {
        $cmake=Get-Content -Raw "$src/CMakeLists.txt"
        if ($cmake -match 'project\(\w+\s+VERSION\s+(\d+\.\d+\.\d+)') {
            if ($version -and $version -ne $Matches[1]) { throw "$src version mismatch between WiX and CMake" }
            $version=$Matches[1]
        }
    }
    if (!$version) { throw "Cannot determine version for $src" }
    return [version]$version
}

function Build-ReleaseMsi($product) {
    $src=Join-Path $root $product.Folder
    $id=$product.Id
    if ($id -ne 'FW3Search') {
        $build=if ($id -eq 'FW3MailClient') {"$src/build/release"} else {"$src/build"}
        $cache="$build/CMakeCache.txt"
        $cmake='cmake.exe'
        if (Test-Path $cache) {
            $cmake=((Select-String -Path $cache -Pattern '^CMAKE_COMMAND:INTERNAL=').Line -split '=',2)[1]
        } else {
            if (!(Get-Command $cmake -ErrorAction SilentlyContinue)) {
                $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -property installationPath
                $cmake="$vs/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
            }
            & $cmake -S $src -B $build -A x64
            if ($LASTEXITCODE) { throw "Configure failed for $id" }
        }
        $goal=switch ($id) {
            FW3Design {'DesignRelease'}
            FW3ImageEdit {'ImageEditRelease'}
            FW3ImageView {'FW3ImageViewDist'}
            default {"$($id)Msi"}
        }
        & $cmake --build $build --config Release --target $goal --parallel 4
        if ($LASTEXITCODE) { throw "Release build failed for $id" }
    }
    if ($id -in 'FW3Search','FW3ImageView') {
        & "$src/build-installer.cmd"
        if ($LASTEXITCODE) { throw "MSI build failed for $id" }
    }
}

function Test-ReleaseMsi($product,$file,$version) {
    $wi=New-Object -ComObject WindowsInstaller.Installer
    $db=$wi.OpenDatabase($file.FullName,0)
    $props=foreach ($property in 'ProductName','ProductVersion','UpgradeCode','Manufacturer') {
        $view=$db.OpenView("SELECT Value FROM Property WHERE Property='$property'")
        $null=$view.Execute()
        $view.Fetch().StringData(1)
    }
    $view=$db.OpenView('SELECT FileSize FROM File')
    $null=$view.Execute()
    $total=0L
    while ($row=$view.Fetch()) { $total+=$row.IntegerData(1) }
    if ($props[0] -cne $product.Name -or $props[1] -ne "$version" -or $props[2] -cne $product.Upgrade -or
        $props[3] -cne 'FW3' -or $db.SummaryInformation(0).Property(7) -notlike 'x64;*' -or
        $total -le 0 -or $total -gt 10000000 -or $file.Length -gt 10000000) { throw "Invalid MSI $file" }
    Write-Host "$($product.Id) $version installed=$total MSI=$($file.Length)"
}

$remote=@(ssh @sshOptions $Target 'cd /opt/fw3-updates && if test -f last-release.txt; then cat last-release.txt; else echo EMPTY; fi')
if ($LASTEXITCODE -or !$remote.Count) { throw 'Cannot read server inventory' }
$empty=$remote.Count -eq 1 -and $remote[0] -ceq 'EMPTY'
$inventory=[ordered]@{}
$versions=@{}
if ($empty) {
    if (!$All) { throw 'First publication requires -All' }
    $base='0'*64
} else {
    foreach ($row in $remote) {
        if ($row -cnotmatch '^(FW3\w+) (\d+\.\d+\.\d+) ([a-f0-9]{64})$' -or
            !$products.Contains($Matches[1]) -or $inventory.Contains($Matches[1])) { throw "Invalid server row $row" }
        $inventory[$Matches[1]]=$row
        $versions[$Matches[1]]=[version]$Matches[2]
    }
    if ($inventory.Count -ne $products.Count) { throw 'Incomplete server inventory' }
    $sha=[Security.Cryptography.SHA256]::Create()
    try { $base=[BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::ASCII.GetBytes(($remote -join "`n")+"`n"))).Replace('-','').ToLowerInvariant() }
    finally { $sha.Dispose() }
}
$changes=[ordered]@{}
foreach ($id in $products.Keys) {
    if (!$All -and $id -notin $selected) { continue }
    $version=Get-SourceVersion $products[$id]
    if (!$empty -and $version -lt $versions[$id]) { throw "$id would downgrade $($versions[$id]) to $version" }
    if (!$empty -and $version -eq $versions[$id]) { Write-Host "$id $version unchanged"; continue }
    $changes[$id]=$version
    Write-Host "$id $($versions[$id]) -> $version"
}
if (!$changes.Count -and !$Renew) { Write-Host 'No new versions. No build, upload or announcement.'; return }
if ($Plan) { Write-Host "MSI uploads planned: $($changes.Count)"; return }

$stage=New-Item -ItemType Directory -Force "$PSScriptRoot/../build/publish/$([guid]::NewGuid().ToString('N'))"
$files=@()
$oldPath=$env:PATH
try {
    $env:PATH="$root\FW3 Compress\build\wix-tools;$oldPath"
    foreach ($id in $changes.Keys) {
        Build-ReleaseMsi $products[$id]
        $file=Copy-Item -LiteralPath "$root/$id-Setup.msi" -Destination $stage.FullName -PassThru
        Test-ReleaseMsi $products[$id] $file $changes[$id]
        $files+=$file.FullName
        $inventory[$id]="$id $($changes[$id]) $((Get-FileHash $file.FullName).Hash.ToLowerInvariant())"
    }
} finally { $env:PATH=$oldPath }
$list=Join-Path $stage.FullName 'release.txt'
[IO.File]::WriteAllText($list,($inventory.Values -join "`n")+"`n",[Text.Encoding]::ASCII)
$hash=(Get-FileHash $list).Hash.ToLowerInvariant()
$dest="fw3-publish/$hash"
ssh @sshOptions $Target "mkdir -p -m 700 $dest"
if ($LASTEXITCODE) { throw 'SSH staging failed' }
Write-Host "Uploading $($files.Count) MSI(s) and release.txt"
scp @sshOptions @files $list "$($Target):$dest/"
if ($LASTEXITCODE) { throw 'Upload failed' }
$command="bash /opt/fw3-updates/publish.sh $dest $hash $base"
if ($SudoPassword) {
    ([pscredential]::new('sudo',$SudoPassword)).GetNetworkCredential().Password | ssh @sshOptions -T $Target "sudo -S -p '' -- $command"
} else {
    ssh @sshOptions -t $Target "sudo -- $command"
}
if ($LASTEXITCODE) { throw 'Publication failed. Check server output before retrying.' }
