param(
    [Parameter(Mandatory = $true)][string]$Executable,
    [Parameter(Mandatory = $true)][ValidatePattern('^[A-Fa-f0-9]{40}$')][string]$Thumbprint,
    [Parameter(Mandatory = $true)][string]$PublicCertificate
)
$ErrorActionPreference = 'Stop'
$certificate = Get-ChildItem Cert:\CurrentUser\My,Cert:\LocalMachine\My -CodeSigningCert |
    Where-Object { $_.Thumbprint -eq $Thumbprint -and $_.HasPrivateKey } | Select-Object -First 1
if (!$certificate) { throw 'The configured Windows code-signing certificate with its private key was not found.' }
$signature = Set-AuthenticodeSignature -LiteralPath $Executable -Certificate $certificate -HashAlgorithm SHA256
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Thumbprint -ne $Thumbprint) {
    throw "Windows did not validate the expected consent worker signature ($($signature.Status))."
}
[IO.File]::WriteAllBytes($PublicCertificate, $signature.SignerCertificate.RawData)
