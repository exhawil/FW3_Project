param([switch]$TestFirewall)
$ErrorActionPreference = 'Stop'

$cli = Join-Path $PSScriptRoot 'build/Release/fw3guard.exe'
$node = (Get-Command node.exe).Source
$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
$admin = $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if ($TestFirewall -and -not $admin) { throw 'Run -TestFirewall from an administrator PowerShell.' }

function Read-Ports {
    $lines = & $cli ports list
    if ($LASTEXITCODE -ne 0) { throw 'Port discovery or firewall query failed.' }
    $lines | ConvertFrom-Csv -Delimiter ([char]9) -Header Protocol, Port, PID, Scope, Addresses, Rule, App, Process, Path
}

$testDir = Join-Path $env:TEMP ('FW3 Guard ports ' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testDir | Out-Null
$fixtureExe = Join-Path $testDir 'fw3-port-fixture.exe'
$fixtureScript = Join-Path $testDir 'listener.cjs'
$output = Join-Path $testDir 'ports.json'
$fixture = $null
$enabledRules = [Collections.Generic.List[object]]::new()
try {
    Copy-Item -LiteralPath $node -Destination $fixtureExe
    @'
const net = require('node:net');
const dgram = require('node:dgram');
const fs = require('node:fs');

async function tcp(host) {
    const socket = net.createServer();
    await new Promise((resolve, reject) => socket.once('error', reject).listen(0, host, resolve));
    return socket.address().port;
}

async function main() {
    const network = await tcp('0.0.0.0');
    const loopback = await tcp('127.0.0.1');
    let ipv6 = 0;
    try { ipv6 = await tcp('::1'); } catch (error) {
        if (!['EADDRNOTAVAIL', 'EAFNOSUPPORT'].includes(error.code)) throw error;
    }
    const datagram = dgram.createSocket('udp4');
    await new Promise((resolve, reject) => datagram.once('error', reject).bind(0, '0.0.0.0', resolve));
    fs.writeFileSync(process.argv[2], JSON.stringify({ network, loopback, ipv6, udp: datagram.address().port }));
}

main().catch(error => { console.error(error); process.exit(1); });
'@ | Set-Content -LiteralPath $fixtureScript -Encoding utf8
    $fixture = Start-Process -FilePath $fixtureExe -ArgumentList ('"' + $fixtureScript + '" "' + $output + '"') -WindowStyle Hidden -PassThru
    for ($attempt = 0; $attempt -lt 60 -and -not (Test-Path -LiteralPath $output); $attempt++) {
        if ($fixture.HasExited) { throw 'The socket fixture exited.' }
        Start-Sleep -Milliseconds 100
    }
    $ports = Get-Content -Raw -LiteralPath $output | ConvertFrom-Json
    $before = @(Read-Ports | Where-Object Path -eq $fixtureExe)
    $targets = @(
        @{ Protocol = 'TCP'; Port = $ports.network; Scope = 'network'; Address = '0.0.0.0' },
        @{ Protocol = 'TCP'; Port = $ports.loopback; Scope = 'loopback'; Address = '127.0.0.1' },
        @{ Protocol = 'UDP'; Port = $ports.udp; Scope = 'network'; Address = '0.0.0.0' }
    )
    if ($ports.ipv6) { $targets += @{ Protocol = 'TCP'; Port = $ports.ipv6; Scope = 'loopback'; Address = '::1' } }
    foreach ($target in $targets) {
        $matching = @($before | Where-Object {
            $_.Protocol -eq $target.Protocol -and $_.Port -eq $target.Port -and
            $_.Scope -eq $target.Scope -and ($_.Addresses -split ',') -contains $target.Address -and
            ($_.PID -split ',') -contains $fixture.Id -and $_.Process -eq 'fw3-port-fixture.exe' -and $_.Rule -eq 'off'
        })
        if ($matching.Count -ne 1) { throw "Incorrect $($target.Protocol) endpoint for scope $($target.Scope)." }
    }
    "Detected $($targets.Count) TCP/UDP endpoints with correct process identity, address and scope."
    if (-not $admin) {
        & $cli ports block TCP $ports.network $fixtureExe 2>$null
        if ($LASTEXITCODE -ne 2) { throw 'The CLI did not require elevation.' }
        'Non-elevated mutation rejected.'
    }
    if ($TestFirewall) {
        $policy = New-Object -ComObject HNetCfg.FwPolicy2
        foreach ($target in $targets | Where-Object { $_.Scope -eq 'network' }) {
            & $cli ports block $target.Protocol $target.Port $fixtureExe
            if ($LASTEXITCODE -ne 0) { throw 'Could not create the fixture rule.' }
            $enabledRules.Add($target)
            $protocol = if ($target.Protocol -eq 'TCP') { 6 } else { 17 }
            $stored = @($policy.Rules | Where-Object {
                $_.ApplicationName -eq $fixtureExe -and $_.LocalPorts -eq $target.Port -and $_.Protocol -eq $protocol
            })
            if ($stored.Count -ne 1 -or $stored[0].Direction -ne 1 -or $stored[0].Action -ne 0 -or
                -not $stored[0].Enabled -or $stored[0].Profiles -ne 2147483647) { throw 'Firewall rule scope or properties differ.' }
        }
        $on = @(Read-Ports | Where-Object { $_.Path -eq $fixtureExe -and $_.Rule -eq 'on' })
        if ($on.Count -ne 2) { throw 'The reported state or block scope differs.' }
        $fixture.Kill()
        if (-not $fixture.WaitForExit(5000)) { throw 'The test listener did not exit.' }
        $closed = @(Read-Ports | Where-Object { $_.Path -eq $fixtureExe -and $_.Scope -eq 'closed' -and $_.Rule -eq 'on' })
        if ($closed.Count -ne 2) { throw 'The saved rules disappeared from the view after app exit.' }
        foreach ($target in $enabledRules) {
            & $cli ports unblock $target.Protocol $target.Port $fixtureExe
            if ($LASTEXITCODE -ne 0) { throw 'Could not remove the fixture rule.' }
        }
        if (Read-Ports | Where-Object Path -eq $fixtureExe) { throw 'The removed rules are still visible.' }
        $enabledRules.Clear()
        'Verified TCP/UDP inbound rule scope, status after process exit, and rule removal.'
    }
} finally {
    foreach ($target in $enabledRules) { & $cli ports unblock $target.Protocol $target.Port $fixtureExe }
    if ($fixture -and -not $fixture.HasExited) { $fixture.Kill(); [void]$fixture.WaitForExit(5000) }
    foreach ($file in @($output, $fixtureScript, $fixtureExe)) {
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file }
    }
    Remove-Item -LiteralPath $testDir
}
