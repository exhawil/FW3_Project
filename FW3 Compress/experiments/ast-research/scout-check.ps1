param(
    [string]$Archive = (Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 Compress/AST Bench/research1075')
)
$ErrorActionPreference = 'Stop'
$Results = Join-Path $PSScriptRoot results
$Checks = @{
    1815='scout'
    1816='route-screen'
    1821='stride-batch'
    1822='ticket-check'
    1823='finish-proof'
    1829='scout-edge'
    1830='scout-null'
    1831='ticket-check'
}
$Engines = @{
    1765='4553257E687B8958EA70F40CEB3F3EC52F77EBB0AA4A9DEADD8011BE3657C1C5'
    1815='2F16600952E199A05C3D3A1AFB38B0C08DFAE7B8D4F2127AA9CE88890F8A8F7B'
    1816='ECEFFC347AD40016988C461D38F8889A5E1823A8612E5437CA398A420A189E0D'
    1817='85C8BC66349DBA687445B8BF2917DE1F10C35E00A4AE84977A80508662221521'
    1818='948E411D2FA7C0C94224CA88E0D4ADD026992BB00DCF705EF4010F4D5DE37868'
}
foreach ($Id in 1815..1831) {
    $File = Join-Path $Results "$Id.csv"
    $Folder = Join-Path $Archive "$Id"
    $Verifier = if ($Checks.ContainsKey($Id)) { $Checks[$Id] }
                elseif ($Id -ge 1824) { 'stride-panel' }
                else { 'stride-check' }
    if ((Get-FileHash -LiteralPath $File).Hash -ne (Get-FileHash -LiteralPath "$Folder/$Id.csv").Hash) {
        throw "CSV mismatch $Id"
    }
    $Required = if ($Id -lt 1819) { 1765,$Id }
                elseif ($Id -ne 1830) { 1765,1817,1818 }
                else { 1765,1818 }
    foreach ($Engine in $Required) {
        if ((Get-FileHash -LiteralPath "$Folder/duo$Engine.dll").Hash -ne $Engines[$Engine]) {
            throw "Engine mismatch $Id $Engine"
        }
    }
    if ($Id -eq 1830 -and (Get-FileHash -LiteralPath "$Folder/clone1765.dll").Hash -ne $Engines[1765]) {
        throw 'Control copy mismatch'
    }
    py -B "$PSScriptRoot/$Verifier.py" $File | Out-Null
    if ($LASTEXITCODE) { throw "Validation failed $Id" }
    Write-Output "$Id verified"
}
py -B "$PSScriptRoot/scout-study.py" $Results bench frames panels eff
if ($LASTEXITCODE) { throw 'Failed to summarize results' }
