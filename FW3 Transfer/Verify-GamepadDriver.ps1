param([Parameter(Mandatory = $true)][string]$Directory)
$ErrorActionPreference = 'Stop'
$folder = (Resolve-Path -LiteralPath $Directory).Path
$library = Join-Path $folder 'DuoController.dll'
$catalog = Join-Path $folder 'DuoController.cat'
$inf = Join-Path $folder 'DuoController.inf'
$dllSignature = Get-AuthenticodeSignature -LiteralPath $library
$catSignature = Get-AuthenticodeSignature -LiteralPath $catalog
if ($dllSignature.Status -ne 'Valid' -or $catSignature.Status -ne 'Valid' -or
    $dllSignature.SignerCertificate.Thumbprint -ne $catSignature.SignerCertificate.Thumbprint) {
    throw 'The gamepad DLL and driver catalog must have valid signatures from the same publisher.'
}
$kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10/bin'
$signTool = Get-ChildItem $kits -Filter 'signtool.exe' -Recurse -File |
    Where-Object { $_.Directory.Name -eq 'x64' } |
    Sort-Object FullName -Descending | Select-Object -First 1
if (!$signTool) { throw 'The Windows SDK SignTool is required to verify the gamepad driver catalog.' }
foreach ($file in $library, $inf) {
    & $signTool.FullName verify /pa /c $catalog $file
    if ($LASTEXITCODE -ne 0) { throw "The gamepad driver catalog does not verify $file." }
}
