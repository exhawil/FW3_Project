# Installs the Windows x64 scrcpy distribution, including its bundled ADB.
$ErrorActionPreference = 'Stop'
$version = '5.0.1'
$package = "scrcpy-win64-v$version"
$expectedHash = 'B12A2C4EE8BE317422451FC7DCF8EE20A71B5EA7EF9AD73DDD825A25316227A5'
$url = "https://github.com/Genymobile/scrcpy/releases/download/v$version/$package.zip"
$documents = [Environment]::GetFolderPath([Environment+SpecialFolder]::MyDocuments)
if (!$documents) { throw 'Windows Documents folder is unavailable.' }
$tools = Join-Path $documents 'FW3 Data\FW3 Transfer\Android Tools'
$destination = Join-Path $tools $package

function Test-Tools([string]$folder) {
    foreach ($name in 'scrcpy.exe','scrcpy-server','adb.exe','AdbWinApi.dll','AdbWinUsbApi.dll',
        'SDL3.dll','avcodec-63.dll','avformat-63.dll','avutil-61.dll','swresample-7.dll','libusb-1.0.dll') {
        if (!(Test-Path -LiteralPath (Join-Path $folder $name) -PathType Leaf)) { return $false }
    }
    return $true
}

if (Test-Tools $destination) {
    Write-Output $destination
    return
}
if (Test-Path -LiteralPath $destination) {
    throw "Incomplete installation. Move the existing folder aside before retrying: $destination"
}

$tools = [IO.Directory]::CreateDirectory($tools).FullName
$stage = [IO.Directory]::CreateDirectory((Join-Path $tools ('.install-' + [Guid]::NewGuid()))).FullName
if (![string]::Equals([IO.Path]::GetDirectoryName($stage), $tools, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The temporary installation folder lies outside Android Tools.'
}
try {
    $archive = Join-Path $stage "$package.zip"
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -Uri $url -OutFile $archive -UseBasicParsing -TimeoutSec 120
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $expectedHash) {
        throw "Checksum verification failed for $package.zip."
    }
    Expand-Archive -LiteralPath $archive -DestinationPath $stage
    $extracted = Join-Path $stage $package
    if (!(Test-Tools $extracted)) { throw 'The downloaded distribution is incomplete.' }
    try {
        [IO.Directory]::Move($extracted, $destination)
    } catch [IO.IOException] {
        if (!(Test-Tools $destination)) { throw }
    }
    Write-Output $destination
} finally {
    [IO.Directory]::Delete($stage, $true)
}
