$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../build"
$root = Join-Path $env:TEMP ("fw3-images-"+[guid]::NewGuid())
try {
    $vc='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
    $flags='/nologo /EHsc /utf-8 /std:c++20 /O2 /MT /Gy /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_WIN32_WINNT=0x0A00'
    $libs=((Select-String '<AdditionalDependencies>Release\\transfer.lib' fw3lan.vcxproj |Select-Object -First 1).Line.Trim() -replace '<[^>]*>','').Replace(';',' ')
    # Re-link cli.obj against an isolated transport. Do not listen on the live Transfer port.
    $code=Get-Content ../transfer.cpp -Raw
    $code=$code.Remove($code.IndexOf('fs::path data_folder() {'),$code.IndexOf('std::string utf8(std::wstring_view value) {')-$code.IndexOf('fs::path data_folder() {')).Insert($code.IndexOf('fs::path data_folder() {'),'fs::path data_folder() { return fs::current_path(); }')
    $code=$code.Replace('const auto target = ipv4_target(address);','auto target = ipv4_target(address); unsigned short p{}; if (!(std::ifstream("test-port.txt") >> p) || !p || !is_loopback(target.sin_addr.s_addr)) fail(L"test port"); target.sin_port=htons(p);')
    if(!$code.Contains('htons(p)')){throw 'Missing test port'}
    Set-Content -Encoding utf8 images-loopback.cpp -Value ('#define FW3_TRANSFER_APP_VERSION "test"'+[Environment]::NewLine+$code)
    $objects='fw3lan.dir\Release\cli.obj fw3lan.dir\Release\android_toolbar.obj fw3lan.dir\Release\ssh_enroll.obj'
    cmd.exe /d /c "call ""$vc"" >nul && cl $flags /I.. images-loopback.cpp $objects /Fe:images-cli.exe /link /OPT:REF $libs && cl $flags /I.. ../tests/images.cpp /Fe:images-test.exe /link /OPT:REF $libs"
    if($LASTEXITCODE){throw 'Build failed'}
    New-Item -ItemType Directory $root | Out-Null
    $edit="$env:ProgramFiles\FW3 ImageEdit\fw3imgedit.exe"
    & $edit new 61 37 FF5A23 "$root\source.png" |Out-Null
    if($LASTEXITCODE){throw 'Image creation failed'}
    foreach($kind in 'ok','partial','empty'){
        $zip=[IO.Compression.ZipFile]::Open("$root\$kind.zip",'Create')
        try {
            [void]$zip.CreateEntry('ignore.txt')
            if($kind -ne 'empty'){
                [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,"$root\source.png",'a/테스트.png')
                if($kind -eq 'ok'){
                    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,"$root\source.png",'../테스트.png')
                }else{
                    $bad=$zip.CreateEntry('invalid.png').Open();try{$bad.WriteByte(1)}finally{$bad.Dispose()}
                }
            }
        } finally {$zip.Dispose()}
    }
    Set-Content "$root\broken.zip" 'invalid'
    & .\images-test.exe $root
    if($LASTEXITCODE){throw 'Image workflow failed'}
    foreach($ext in 'png','jpg','bmp','tiff'){
        foreach($index in 1,2){
            $path=Join-Path $root "$ext\$( $index )_테스트.$ext"
            $info=& $edit info $path
            if($LASTEXITCODE -or "$info" -notmatch '61' -or "$info" -notmatch '37'){throw "bad image $path $info"}
        }
    }
    if(Test-Path "$root\테스트.png"){throw 'Unsafe archive path'}
    'PASS eight recovered images decoded at 61x37'
} finally {
    Pop-Location
    if ((Split-Path $root -Parent) -eq $env:TEMP -and (Split-Path $root -Leaf) -match '^fw3-images-[0-9a-f-]{36}$' -and (Test-Path -LiteralPath $root)) {
        Remove-Item -LiteralPath $root -Recurse -Force
    }
}
