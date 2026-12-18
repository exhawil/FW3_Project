[CmdletBinding()]
param(
    [string]$CandidateMsi,
    [string]$PreviousMsi,
    [switch]$InspectOnly,
    [switch]$PayloadOnly,
    [string]$SandboxBundle,
    [string]$LogRoot = [IO.Path]::GetTempPath()
)

$ErrorActionPreference = 'Stop'
if (([int][bool]$InspectOnly + [int][bool]$PayloadOnly + [int][bool]$SandboxBundle) -gt 1) {
    throw 'Choose only one of -InspectOnly, -PayloadOnly or -SandboxBundle.'
}
if (!$CandidateMsi) { $CandidateMsi = Join-Path $PSScriptRoot '../FW3MailClient-Setup.msi' }
$productName = 'FW3 MailClient'
$upgradeCode = '{4B8DF9D9-99D9-4B07-9C1A-6DFA4D15AE71}'
$installer = New-Object -ComObject WindowsInstaller.Installer

function Read-Package([string]$Path) {
    $file = Get-Item -LiteralPath $Path
    $db = $installer.GetType().InvokeMember('OpenDatabase','InvokeMethod',$null,$installer,@($file.FullName,0))
    $properties = @{}
    $view = $db.OpenView('SELECT Property,Value FROM Property')
    $view.Execute() | Out-Null
    while ($row = $view.Fetch()) { $properties[$row.StringData(1)] = $row.StringData(2) }
    $view.Close()
    if ($properties.ProductName -ne $productName -or $properties.UpgradeCode -ne $upgradeCode -or
        $properties.ALLUSERS -ne '1') { throw "Unexpected machine-wide product in $Path" }
    $view = $db.OpenView('SELECT Cabinet FROM Media')
    $view.Execute() | Out-Null
    $cabinet = $view.Fetch()
    $cabinetName = if ($cabinet) { $cabinet.StringData(1) }
    $view.Close()
    $view = $db.OpenView('SELECT Name FROM _Streams')
    $view.Execute() | Out-Null
    $embedded = $false
    while ($row = $view.Fetch()) {
        if ('#' + $row.StringData(1) -eq $cabinetName) { $embedded = $true }
    }
    $view.Close()
    if (!$embedded) { throw "Embedded installer files are missing in $Path" }
    $view = $db.OpenView('SELECT FileSize FROM File')
    $view.Execute() | Out-Null
    $payload = 0L
    while ($row = $view.Fetch()) { $payload += $row.IntegerData(1) }
    $view.Close()
    if ($file.Length -gt 10000000 -or $payload -gt 10000000) { throw "Installer exceeds 10 MB in $Path" }
    [pscustomobject]@{ Path=$file.FullName; Code=$properties.ProductCode; Version=[version]$properties.ProductVersion;
                       InstallerBytes=$file.Length; InstalledBytes=$payload }
}

$candidate = Read-Package $CandidateMsi
$previous = if ($PreviousMsi) { Read-Package $PreviousMsi }
if ($previous -and ($previous.Version -ge $candidate.Version -or $previous.Code -eq $candidate.Code)) {
    throw 'The upgrade test needs an older installer with a distinct product code.'
}
$candidate | Format-List
if ($previous) { $previous | Format-List }
if ($InspectOnly) { return }

if ($SandboxBundle) {
    $bundle = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($SandboxBundle)
    if (Test-Path -LiteralPath $bundle) {
        if (!(Test-Path -LiteralPath $bundle -PathType Container) -or
            (Get-ChildItem -LiteralPath $bundle -Force | Select-Object -First 1)) {
            throw 'Choose a new or empty directory for the Sandbox bundle.'
        }
    }
    $inputDir = Join-Path $bundle 'input'
    $resultsDir = Join-Path $bundle 'results'
    $null = New-Item -ItemType Directory -Path $inputDir,$resultsDir -Force
    Copy-Item -LiteralPath $candidate.Path -Destination (Join-Path $inputDir 'candidate.msi')
    if ($previous) { Copy-Item -LiteralPath $previous.Path -Destination (Join-Path $inputDir 'previous.msi') }
    Copy-Item -LiteralPath $PSCommandPath -Destination $inputDir
    @'
param([string]$Results = 'C:\FW3QAResults')
$ErrorActionPreference = 'Stop'
# Stage on a local guest volume so Windows Installer can read its source.
$work = Join-Path ([IO.Path]::GetTempPath()) ('fw3mail-qa-' + [guid]::NewGuid().ToString('N'))
$resultFile = Join-Path $Results 'result.txt'
Start-Transcript -LiteralPath (Join-Path $Results 'run.log') | Out-Null
try {
    'RUNNING' | Set-Content -LiteralPath $resultFile
    $localLogs = Join-Path $work 'logs'
    $null = New-Item -ItemType Directory -Path $localLogs -Force
    $test = @{ CandidateMsi = (Join-Path $work 'candidate.msi'); LogRoot = $localLogs }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'candidate.msi') -Destination $work
    $previous = Join-Path $PSScriptRoot 'previous.msi'
    if (Test-Path -LiteralPath $previous) {
        Copy-Item -LiteralPath $previous -Destination $work
        $test.PreviousMsi = Join-Path $work 'previous.msi'
    }
    try {
        & (Join-Path $PSScriptRoot 'test-installer.ps1') @test
    } finally {
        Get-ChildItem -LiteralPath $localLogs | Copy-Item -Destination $Results -Recurse
    }
    'PASS' | Set-Content -LiteralPath $resultFile
} catch {
    Write-Host ($_ | Out-String)
    'FAIL' | Set-Content -LiteralPath $resultFile
    exit 1
} finally {
    Stop-Transcript | Out-Null
}
'@ | Set-Content -LiteralPath (Join-Path $inputDir 'run.ps1') -Encoding UTF8
    $launcher = Join-Path $bundle 'Start-FW3-MailClient-QA.ps1'
    @'
param([switch]$PrepareOnly)
$ErrorActionPreference = 'Stop'
$inputDir = Join-Path $PSScriptRoot 'input'
$resultsDir = Join-Path $PSScriptRoot 'results'
if (!(Test-Path -LiteralPath (Join-Path $inputDir 'candidate.msi') -PathType Leaf) -or
    !(Test-Path -LiteralPath (Join-Path $inputDir 'run.ps1') -PathType Leaf)) {
    throw 'Keep the input folder with the Sandbox QA launcher.'
}
$null = New-Item -ItemType Directory -Force -Path $resultsDir
$inputXml = [Security.SecurityElement]::Escape($inputDir)
$resultsXml = [Security.SecurityElement]::Escape($resultsDir)
$configuration = Join-Path $PSScriptRoot 'FW3-MailClient-QA.wsb'
@"
<Configuration>
  <vGPU>Disable</vGPU>
  <Networking>Disable</Networking>
  <AudioInput>Disable</AudioInput>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <MappedFolders>
    <MappedFolder>
      <HostFolder>$inputXml</HostFolder>
      <SandboxFolder>C:\FW3QAInput</SandboxFolder>
      <ReadOnly>true</ReadOnly>
    </MappedFolder>
    <MappedFolder>
      <HostFolder>$resultsXml</HostFolder>
      <SandboxFolder>C:\FW3QAResults</SandboxFolder>
      <ReadOnly>false</ReadOnly>
    </MappedFolder>
  </MappedFolders>
  <LogonCommand>
    <Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\FW3QAInput\run.ps1</Command>
  </LogonCommand>
</Configuration>
"@ | Set-Content -LiteralPath $configuration -Encoding UTF8
if ($PrepareOnly) {
    Get-Item -LiteralPath $configuration
    return
}
$sandbox = Join-Path $env:windir 'System32/WindowsSandbox.exe'
if (!(Test-Path -LiteralPath $sandbox -PathType Leaf)) {
    throw 'Windows Sandbox is unavailable on this PC.'
}
& $sandbox $configuration
'@ | Set-Content -LiteralPath $launcher -Encoding UTF8
    & $launcher -PrepareOnly
    return
}

function Invoke-Msi([string]$Operation,[string]$Target,[string]$Stage,[string[]]$Options = @()) {
    $log = Join-Path $logs ($Stage + '.log')
    $installerArguments = @($Operation, ('"'+$Target+'"'), '/qn', '/norestart', '/l*v', ('"'+$log+'"')) + $Options
    $result = Start-Process (Join-Path $env:windir 'System32/msiexec.exe') -ArgumentList $installerArguments -WindowStyle Hidden -PassThru -Wait
    if ($result.ExitCode -ne 0) { throw "MSI $Stage returned $($result.ExitCode). See $log" }
}

function Assert-Reader([string]$Bin,[string]$MessageId,[string]$StoreFile) {
    $gui = Join-Path $Bin 'FW3MailClient.exe'
    $arguments = @('--store', ('"' + $StoreFile + '"'), '--read', $MessageId)
    $reader = Start-Process -FilePath $gui -ArgumentList $arguments -PassThru
    try {
        $deadline = [Diagnostics.Stopwatch]::StartNew()
        $readerTitle = "$productName $([char]0x2014) *"
        do {
            $reader.Refresh()
            if ($reader.HasExited) { throw "The mail reader exited with code $($reader.ExitCode)." }
            if ($reader.MainWindowTitle -like $readerTitle -and $reader.CloseMainWindow()) {
                if (!$reader.WaitForExit(10000) -or $reader.ExitCode -ne 0) {
                    throw 'The mail reader did not close normally.'
                }
                return
            }
            Start-Sleep -Milliseconds 100
        } while ($deadline.ElapsedMilliseconds -lt 15000)
        throw 'The mail reader did not open the test message.'
    } finally {
        if (!$reader.HasExited) { $reader.Kill() }
        $reader.Dispose()
    }
}

function Assert-Payload([string]$Bin) {
    $cli = Join-Path $Bin 'fw3mail.exe'
    $gui = Get-Item -LiteralPath (Join-Path $Bin 'FW3MailClient.exe')
    $version = & $cli --version
    if ($LASTEXITCODE -ne 0 -or $version -ne $candidate.Version.ToString() -or
        $gui.VersionInfo.FileVersion -ne $candidate.Version.ToString()) {
        throw 'Packaged executable versions do not match the MSI.'
    }
    $message = Join-Path $logs 'payload.eml'
    $store = Join-Path $logs 'payload.fw3mail'
    $attachments = Join-Path $logs 'attachments'
    $null = New-Item -ItemType Directory -Path $attachments
    $eml = @'
Subject: FW3 installer payload fixture
From: Stock Team <dispatch123@example.invalid>
To: Purchase Team <orders456@example.invalid>
Cc: Audit Team <audit789@example.invalid>
Message-ID: <payload-fixture@example.invalid>
MIME-Version: 1.0
Content-Type: multipart/mixed; boundary="fw3-qa"

--fw3-qa
Content-Type: text/plain

This message verifies the packaged search and reader.
--fw3-qa
Content-Type: text/plain; name="sample.txt"
Content-Disposition: attachment; filename="sample.txt"
Content-Transfer-Encoding: base64

RlczIGF0dGFjaG1lbnQ=
--fw3-qa--
'@
    [IO.File]::WriteAllText($message,($eml -replace '\r?\n',"`r`n") + "`r`n")
    $id = & $cli --store $store import $message
    if ($LASTEXITCODE -ne 0 -or $id -notmatch '^\d+$') { throw 'The packaged CLI could not import the fixture.' }
    function Test-PersonSearch {
        foreach ($scope in 'search','search-mailbox') {
            $prefix = @($scope)
            if ($scope -eq 'search') { $prefix += 'Inbox' }
            foreach ($term in 'stock','dispatch123','purchase','orders456','audit789','payload') {
                foreach ($field in '--from','--to') {
                    $expected = if ($field -eq '--from') { $term -in 'stock','dispatch123' }
                                else { $term -in 'purchase','orders456','audit789' }
                    $response = & $cli --store $store @prefix $term $field 10 0
                    if ($LASTEXITCODE -ne 0) { throw "Search failed for $scope $field $term" }
                    $hits = @($response | ConvertFrom-Json | Where-Object { $_.id -eq [long]$id })
                    if ($hits.Count -ne [int]$expected) { throw "Unexpected results for $scope $field $term" }
                }
            }
        }
    }
    Test-PersonSearch
    & $cli --store $store search-index | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'The packaged CLI could not create the search index.' }
    Test-PersonSearch
    $rows = & $cli --store $store search Inbox 'packaged search and reader'
    if ($LASTEXITCODE -ne 0 -or @(($rows | ConvertFrom-Json) | Where-Object { $_.id -eq [long]$id }).Count -ne 1) {
        throw 'The packaged CLI did not find the fixture by a phrase in the body.'
    }
    $count = & $cli --store $store extract-all $id $attachments
    $file = Join-Path $attachments 'sample.txt'
    if ($LASTEXITCODE -ne 0 -or $count -ne '1' -or [IO.File]::ReadAllText($file) -cne 'FW3 attachment') {
        throw 'The packaged CLI did not save the fixture attachment.'
    }
    Assert-Reader $Bin $id $store
    $backup = Join-Path $logs 'payload-backup.fw3mail'
    & $cli --store $store compact $backup | Out-Null
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $backup -PathType Leaf)) {
        throw 'The packaged CLI could not create the backup mailbox.'
    }
    $digest = (Get-FileHash -LiteralPath $backup).Hash
    $backupFile = Get-Item -LiteralPath $backup
    $backupFile.IsReadOnly = $true
    try {
        Assert-Reader $Bin $id $backup
        $history = & $cli --store $backup file-history --cached
        if ($LASTEXITCODE -ne 0 -or !(($history | ConvertFrom-Json).name -ceq 'sample.txt')) {
            throw 'The packaged CLI could not read cached file history from the backup.'
        }
        $filtered = & $cli --store $backup file-history-search --cached 'sample' '.txt'
        if ($LASTEXITCODE -ne 0 -or !(($filtered | ConvertFrom-Json).name -ceq 'sample.txt')) {
            throw 'The packaged CLI could not search cached file history in the backup.'
        }
        if ((Get-FileHash -LiteralPath $backup).Hash -ne $digest) {
            throw 'A read operation modified the read-only backup mailbox.'
        }
    } finally { $backupFile.IsReadOnly = $false }
}

function Get-UnpackedBin($Package,[string]$Stage) {
    $target = Join-Path $logs $Stage
    Invoke-Msi /a $Package.Path $Stage @("TARGETDIR=`"$target`"")
    $cli = @(Get-ChildItem -LiteralPath $target -Recurse -File -Filter 'fw3mail.exe')
    if ($cli.Count -ne 1) { throw "The unpacked package for $Stage must contain one fw3mail.exe." }
    return $cli[0].DirectoryName
}

function Assert-PreviousMailbox([string]$PreviousBin,[string]$CandidateBin) {
    $oldCli = Join-Path $PreviousBin 'fw3mail.exe'
    $newCli = Join-Path $CandidateBin 'fw3mail.exe'
    $message = Join-Path $logs 'payload.eml'
    $store = Join-Path $logs 'previous.fw3mail'
    $id = & $oldCli --store $store import $message Inbox
    if ($LASTEXITCODE -ne 0 -or $id -notmatch '^\d+$') { throw 'The older package could not create the mailbox fixture.' }
    & $oldCli --store $store flag $id Inbox
    if ($LASTEXITCODE -ne 0) { throw 'The older package could not update the fixture flag.' }
    $digest = (Get-FileHash -LiteralPath $store).Hash
    $rows = & $newCli --store $store list Inbox
    if ($LASTEXITCODE -ne 0 -or @($rows | ConvertFrom-Json | Where-Object {
        $_.id -eq [long]$id -and $_.unread -and $_.flagged
    }).Count -ne 1) { throw 'The candidate could not read the older mailbox and its flags.' }
    $original = Join-Path $logs 'previous-original.eml'
    & $newCli --store $store raw $id $original
    if ($LASTEXITCODE -ne 0 -or (Get-FileHash -LiteralPath $original).Hash -ne (Get-FileHash -LiteralPath $message).Hash) {
        throw 'The candidate could not read the exact original message from the older mailbox.'
    }
    Assert-Reader $CandidateBin $id $store
    if ((Get-FileHash -LiteralPath $store).Hash -ne $digest) { throw 'Reading changed the older mailbox.' }

    & $newCli --store $store search-index | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'The candidate could not build a search index for the older mailbox.' }
    $matches = & $newCli --store $store search Inbox 'packaged search and reader'
    if ($LASTEXITCODE -ne 0 -or @($matches | ConvertFrom-Json | Where-Object { $_.id -eq [long]$id }).Count -ne 1) {
        throw 'The indexed search could not find the message from the older mailbox.'
    }
    & $newCli --store $store read $id Inbox
    if ($LASTEXITCODE -ne 0) { throw 'The candidate could not edit the older mailbox.' }
    $updated = & $newCli --store $store list Inbox
    if ($LASTEXITCODE -ne 0 -or @($updated | ConvertFrom-Json | Where-Object {
        $_.id -eq [long]$id -and !$_.unread -and $_.flagged
    }).Count -ne 1) { throw 'Editing the older mailbox did not preserve the flag and message ID.' }
}

if ($PayloadOnly) {
    $logs = Join-Path $LogRoot ('fw3mail-payload-' + [guid]::NewGuid().ToString('N'))
    $null = New-Item -ItemType Directory -Path $logs
    try {
        $candidateBin = Get-UnpackedBin $candidate 'unpacked'
        Assert-Payload $candidateBin
        'Packaged import, indexed search, attachment extraction, reader, and read-only cached history passed.'
        if ($previous) {
            $previousBin = Get-UnpackedBin $previous 'unpacked-previous'
            Assert-PreviousMailbox $previousBin $candidateBin
            "Mailbox compatibility passed from $($previous.Version) to $($candidate.Version)."
        }
    } finally {
        "Package test logs and files: $logs"
    }
    return
}

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (![Environment]::Is64BitProcess -or !$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run the lifecycle test from elevated 64-bit PowerShell on a disposable Windows machine.'
}

$uninstall = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
$installDir = Join-Path $env:ProgramFiles $productName
$shortcut = Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'FW3 MailClient.lnk'
$appPaths = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths'
$executables = @('fw3mail.exe','FW3MailClient.exe')

function Test-MachinePath {
    $paths = [Environment]::GetEnvironmentVariable('PATH','Machine') -split ';'
    return [bool]($paths | Where-Object { $_.Trim().Trim('"').TrimEnd('\') -eq $installDir } | Select-Object -First 1)
}

function Assert-Removed {
    foreach ($item in Get-ChildItem -LiteralPath $uninstall) {
        if ($item.GetValue('DisplayName') -eq $productName) { throw "$productName is still registered." }
    }
    foreach ($name in $executables) {
        if (Test-Path -LiteralPath (Join-Path $appPaths $name)) { throw "App Paths entry remains for $name" }
    }
    if ((Test-Path -LiteralPath $installDir) -or (Test-Path -LiteralPath $shortcut) -or (Test-MachinePath)) {
        throw 'The install directory, Start menu shortcut or machine PATH entry is still present.'
    }
}

function Assert-Installed($Package) {
    $registration = Get-ItemProperty -LiteralPath (Join-Path $uninstall $Package.Code)
    if ([version]$registration.DisplayVersion -ne $Package.Version) { throw 'Unexpected installed version.' }
    foreach ($name in $executables) {
        $exe = Join-Path $installDir $name
        $registeredPath = (Get-Item -LiteralPath (Join-Path $appPaths $name)).GetValue('')
        if (!(Test-Path -LiteralPath $exe) -or $registeredPath -ne $exe) { throw "Executable registration failed for $name" }
    }
    if (!(Test-MachinePath) -or !(Test-Path -LiteralPath $shortcut)) { throw 'PATH or Start menu shortcut is missing.' }
}

Assert-Removed
$tag = 'fw3mail-msi-' + [guid]::NewGuid().ToString('N')
$logs = Join-Path $LogRoot $tag
$null = New-Item -ItemType Directory -Path $logs
$data = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'FW3 Data/FW3 MailClient'
$null = New-Item -ItemType Directory -Path $data -Force
$mailbox = Join-Path $data ($tag + '.fw3mail')
$message = Join-Path $logs 'fixture.eml'
[IO.File]::WriteAllText($message,"Subject: FW3 installer fixture`r`n`r`nPersist this message across upgrade and removal.`r`n")

function Assert-Mailbox([string]$Stage) {
    if ((Get-FileHash -LiteralPath $mailbox).Hash -ne $mailboxHash) { throw "The mailbox changed during $Stage" }
}

try {
    $first = if ($previous) { $previous } else { $candidate }
    Invoke-Msi /i $first.Path 'first-install'
    Assert-Installed $first
    $cli = Join-Path $installDir 'fw3mail.exe'
    $messageId = & $cli --store $mailbox import $message
    if ($LASTEXITCODE -ne 0 -or $messageId -notmatch '^\d+$') { throw 'The installed CLI could not create a mailbox.' }
    $mailboxHash = (Get-FileHash -LiteralPath $mailbox).Hash
    if ($previous) {
        Invoke-Msi /i $candidate.Path 'upgrade'
        Assert-Installed $candidate
        if (Test-Path -LiteralPath (Join-Path $uninstall $previous.Code)) { throw 'Prior product still registered after upgrade.' }
        Assert-Mailbox 'upgrade'
    }
    $version = & $cli --version
    if ($LASTEXITCODE -ne 0 -or $version -ne $candidate.Version.ToString()) { throw 'Installed CLI version does not match.' }
    $verificationCopy = Join-Path $logs 'verify.fw3mail'
    $roundtrip = Join-Path $logs 'roundtrip.eml'
    Copy-Item -LiteralPath $mailbox -Destination $verificationCopy
    & $cli --store $verificationCopy raw $messageId $roundtrip
    if ($LASTEXITCODE -ne 0 -or (Get-FileHash -LiteralPath $message).Hash -ne (Get-FileHash -LiteralPath $roundtrip).Hash) {
        throw 'The candidate cannot read the original mail bytes.'
    }
    Assert-Reader $installDir $messageId $verificationCopy
    Assert-Payload $installDir
    Invoke-Msi /x $candidate.Code 'remove'
    Assert-Removed
    Assert-Mailbox 'removal'
    if ($previous) {
        Invoke-Msi /i $candidate.Path 'clean-candidate-install'
        Assert-Installed $candidate
        Assert-Reader $installDir $messageId $verificationCopy
        Invoke-Msi /x $candidate.Code 'clean-candidate-remove'
        Assert-Removed
        Assert-Mailbox 'clean reinstall and removal'
    }
    'Installer lifecycle passed.'
} finally {
    foreach ($package in @($candidate,$previous)) {
        if ($package -and (Test-Path -LiteralPath (Join-Path $uninstall $package.Code))) {
            try { Invoke-Msi /x $package.Code ('cleanup-' + $package.Version) }
            catch { Write-Warning $_.Exception.Message }
        }
    }
    foreach ($ending in @('','-wal','-shm','-journal')) {
        $testFile = $mailbox + $ending
        if (Test-Path -LiteralPath $testFile) { Remove-Item -LiteralPath $testFile }
    }
    "Installer logs: $logs"
}
