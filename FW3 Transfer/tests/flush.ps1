param([string]$Label='test')
$ErrorActionPreference='Stop'
if($Label -notmatch '^\w+$'){throw 'invalid label'}
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /EHsc /utf-8 /std:c++20 /O2 /MT /Gy /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs=((Select-String '<AdditionalDependencies>Release\\transfer.lib' fw3lan.vcxproj |Select-Object -First 1).Line.Trim() -replace '<[^>]*>','').Replace(';',' ')
    if(!$libs){throw 'Build Release first'}
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags /I.. ../tests/flush.cpp ../remote_tls.cpp /Fe:flush_$Label.exe /link /OPT:REF $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    & ".\flush_$Label.exe"
    if($LASTEXITCODE){throw 'Folder flush test failed'}
} finally {Pop-Location}
