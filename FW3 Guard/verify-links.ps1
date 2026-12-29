# Run with a live, installed Guard and the Release CLI_Set and Transfer builds.
# Only the local test transport runs. Do not send any diagnostic to a real peer.
param([string]$HostName='example.com')
$ErrorActionPreference='Stop'
$control=Join-Path $PSScriptRoot '..\FW3 CLI_Set\build\release\Release\fw3-control.exe'
$report=Join-Path $PSScriptRoot ("build\fixture-"+[guid]::NewGuid()+".json")
try {
    $json=& $control run guard activity preview $HostName
    if ($LASTEXITCODE -ne 0) {throw "Guard preview failed $LASTEXITCODE"}
    $data=$json | ConvertFrom-Json
    if($data.schema -ne 'fw3.guard.activity.v1' -or (!$data.activity.Count -and !$data.events.Count)) {
        throw 'Expected at least one event from a locally observed test host.'
    }
    foreach($row in (@($data.activity)+@($data.events))) {
        if ($row.host -ne $HostName -or $row.app -match '[/\\]' -or
            ($row.PSObject.Properties.Name -match '^(path|url|target|headers|body|id|score|executableMissing)$')) {
            throw 'Unexpected field or host in the limited report'
        }
    }
    [IO.File]::WriteAllText($report, $json, [Text.UTF8Encoding]::new($false))
    & "$PSScriptRoot\..\FW3 Transfer\tests\transport.ps1" -Label guard -GuardReport $report
} finally {
    if(Test-Path -LiteralPath $report){Remove-Item -LiteralPath $report}
}
