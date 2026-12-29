param([switch]$Interpolation)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../build"
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /I.. /EHsc /utf-8 /std:c++20 /O2 /MT /Gy /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs=((Select-String -SimpleMatch '<AdditionalDependencies>Release\transfer.lib' fw3lan.vcxproj |Select-Object -First 1).Line.Trim() -replace '<[^>]*>','').Replace(';',' ')
    if(!$libs){throw 'Build Release first'}
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags ../tests/gpu-output.cpp /Fe:gpu-output.exe /link /OPT:REF $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    foreach($width in 1920,3840){
        if($Interpolation){
            & .\gpu-output.exe $width --interpolate
            if($LASTEXITCODE){throw "GPU interpolation test failed at width $width"}
        }
        & .\gpu-output.exe $width --tail
        if($LASTEXITCODE){throw "GPU final frame failed at width $width"}
        & .\gpu-output.exe $width --paced
        if($LASTEXITCODE){throw "GPU playout test failed at width $width"}
    }
    foreach($width in 1920,2560,3840){
        & .\gpu-output.exe $width
        if($LASTEXITCODE){throw "NVENC/NVDEC test failed at width $width"}
    }
} finally {Pop-Location}
