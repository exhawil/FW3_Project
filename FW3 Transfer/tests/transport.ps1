param([string]$Label='test',[string]$GuardReport)
$ErrorActionPreference='Stop'
if($Label -notmatch '^\w+$'){throw 'invalid label'}
if($GuardReport){$GuardReport=(Resolve-Path -LiteralPath $GuardReport).Path}
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /EHsc /utf-8 /std:c++20 /O2 /MT /Gy /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs=((Select-String '<AdditionalDependencies>Release\\transfer.lib' fw3lan.vcxproj |Select-Object -First 1).Line.Trim() -replace '<[^>]*>','').Replace(';',' ')
    if(!$libs){throw 'Build Release first'}
    # Keep fault injection inside this test binary. Never bind the live port or broadcast.
    $faults='unsigned short testPort{}; unsigned discoveries{}; sockaddr_in ipv4_target('
    $code=(Get-Content ../transfer.cpp -Raw).Replace('sockaddr_in ipv4_target(', $faults)
    $code=$code.Replace('const auto target = ipv4_target(address);',"auto target = ipv4_target(address);target.sin_port=htons(testPort);")
    if(!$code.Contains('htons(testPort)')){throw 'Missing test port'}
    $code=$code.Replace("stream.put('D');","if ((tree && std::exchange(::loseReceipt,false)) || (itemIndex==4 && std::exchange(::loseFileReceipt,false))) throw Error{L""test receipt lost"",false,true}; stream.put('D');")
    $code=$code.Replace('const auto nearby = discover(stop, {}, nullptr, identityFolder);','++discoveries; const std::vector<Peer> nearby;')
    $publish='auto published = publish(file, folder, name, stop);'
    if(!$code.Contains($publish)){throw 'Missing file publish hook'}
    $code=$code.Replace($publish,'if (name == L"0.dat" && std::exchange(::dropBeforeCommit,false)) throw Error{L"test before commit",false,true}; ' + $publish)
    if(!$code.Contains('++discoveries;') -or !$code.Contains('exchange(::loseReceipt,false)')){throw 'Missing fault hooks'}
    Set-Content -Encoding utf8 -Path transport-test-source.cpp -Value ("bool loseReceipt{}, loseFileReceipt{}, dropBeforeCommit{};" + [Environment]::NewLine + $code)
    (Get-Content ../tests/files.cpp -Raw).Replace('#include "transfer.cpp"','#include "transport-test-source.cpp"') |Set-Content -Encoding utf8 transport-files.cpp
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags /I.. transport-files.cpp ../remote_tls.cpp /Fe:files_$Label.exe /link /OPT:REF $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    if ($GuardReport) { & ".\files_$Label.exe" $GuardReport } else { & ".\files_$Label.exe" }
    if($LASTEXITCODE){throw 'Transfer failed'}
} finally {Pop-Location}
