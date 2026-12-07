param([string]$Cli = (Join-Path $PSScriptRoot 'build/Release/fw3guard.exe'))
$ErrorActionPreference = 'Stop'
$proxySettings = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Internet Settings'
$pac = [uri]$proxySettings.AutoConfigURL
if ((& $Cli status --json | ConvertFrom-Json).protection -ne 'active' -or $pac.Host -ne '127.0.0.1') {
    throw 'FW3 Guard must be running with its Windows PAC to test request attribution.'
}

$probe = 'fw3-history-' + [guid]::NewGuid().ToString('N').Substring(0, 8) + '.doubleclick.net'
if ((& $Cli check $probe) -ne 'block') { throw 'The probe must be blocked before making a request.' }

$app = (Get-Process -Id $PID).ProcessName + '.exe'
$lineBreak = [Environment]::NewLine
1..2 | ForEach-Object {
    $client = [Net.Sockets.TcpClient]::new('127.0.0.1', $pac.Port)
    try {
        $stream = $client.GetStream()
        $stream.ReadTimeout = 3000
        $header = "CONNECT ${probe}:443 HTTP/1.1" + $lineBreak + "Host: ${probe}:443" + $lineBreak + $lineBreak
        $stream.Write([Text.Encoding]::ASCII.GetBytes($header))
        $reader = [IO.StreamReader]::new($stream)
        if ($reader.ReadLine() -ne 'HTTP/1.1 403 Forbidden') { throw 'The proxy did not deny the CONNECT request.' }
    } finally { $client.Dispose() }
}

$proxy = $pac.GetLeftPart([UriPartial]::Authority)
$response = & curl.exe -sS --proxy $proxy --noproxy '' --max-time 4 -o NUL -w '%{http_code}' "http://$probe/"
if ($LASTEXITCODE -ne 0 -or $response -ne '403') { throw 'The proxy did not deny the HTTP request from curl.' }

$rows = @(& $Cli history --apps | ForEach-Object { ,($_ -split ([char]9)) } | Where-Object { $_[1] -eq $probe })
if ($rows.Count -ne 2 -or @($rows | Where-Object { $_[5] -eq $app -and $_[4] -eq '2' }).Count -ne 1 -or
    @($rows | Where-Object { $_[5] -eq 'curl.exe' -and $_[4] -eq '1' }).Count -ne 1) {
    throw 'The same host must have separate rows by app and combine repeat requests from the same executable.'
}
$legacy = @(& $Cli history | ForEach-Object { ,($_ -split ([char]9)) } | Where-Object { $_[1] -eq $probe })
if ($legacy.Count -ne 2 -or @($legacy | Where-Object { $_.Length -ne 5 }).Count -ne 0) {
    throw 'The default history command changed its five-column output.'
}
"Verified two apps, repeat counts, and compatible CLI output. Probe: $probe"
