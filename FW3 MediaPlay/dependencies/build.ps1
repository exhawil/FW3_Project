param(
    [string]$WorkDirectory = (Join-Path $env:TEMP 'fw3-mediaplay-dependencies'),
    [string]$GitDirectory = (Join-Path $env:ProgramFiles 'Git'),
    [int]$Jobs = 8
)

$ErrorActionPreference = 'Stop'
$WorkDirectory = [IO.Path]::GetFullPath($WorkDirectory)
$destination = Join-Path (Split-Path $PSScriptRoot) 'build/deps'
if ($WorkDirectory -match '\s') {
    throw 'FFmpeg requires a working directory with no spaces. Pass -WorkDirectory with a suitable path.'
}

$archives = @(
    @('ffmpeg-8.1.3.tar.xz','https://ffmpeg.org/releases/ffmpeg-8.1.3.tar.xz','7138D28C96D9D3E3AF4EE3D8CAD72741F8FFB40DA90C1112235DEA3ECD3178A3','ffmpeg-8.1.3'),
    @('fribidi-1.0.16.tar.xz','https://github.com/fribidi/fribidi/releases/download/v1.0.16/fribidi-1.0.16.tar.xz','1B1CDE5B235D40479E91BE2F0E88A309E3214C8AB470EC8A2744D82A5A9EA05C','fribidi-1.0.16'),
    @('libass-0.17.5.tgz','https://codeload.github.com/libass/libass/tar.gz/refs/tags/0.17.5','FA286FC9EE1BA3B932703A3DF7B8474D01DC8ABE29EC69B6FA68781DC4BF7ACC','libass-0.17.5'),
    @('freetype-VER-2-14-1.tgz','https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-14-1','44BD69D1F0750603410CFD4F26F1C5523C5A3A087A2DFA8639B757DC7C6677BE','freetype-VER-2-14-1'),
    @('harfbuzz-12.3.2.tgz','https://codeload.github.com/harfbuzz/harfbuzz/tar.gz/refs/tags/12.3.2','3CA6621821E19266710EC1A0CB6146FDC832A75828F7C55FEA5502C2A810C3C8','harfbuzz-12.3.2'),
    @('make-4.4.1-3-x86_64.pkg.tar.zst','https://repo.msys2.org/msys/x86_64/make-4.4.1-3-x86_64.pkg.tar.zst','AF0BDBA17F06FE037F0194069ADAA31A8FE45F1A11381501896AEA1FAE37BD5D','usr/bin/make.exe'),
    @('nasm-3.02-1-x86_64.pkg.tar.zst','https://repo.msys2.org/msys/x86_64/nasm-3.02-1-x86_64.pkg.tar.zst','1AB3D9D7F86F57A66CC506799648527B9215C3EB1B7BD404D886D59B503A05B7','usr/bin/nasm.exe')
)

New-Item -ItemType Directory -Force -Path $WorkDirectory,$destination | Out-Null
foreach ($archive in $archives) {
    $file, $url, $sha256, $extracted = $archive
    $path = Join-Path $WorkDirectory $file
    if (!(Test-Path -LiteralPath $path)) {
        curl.exe --fail --location --silent --show-error --retry 2 $url -o "$path.download"
        if ($LASTEXITCODE) { throw "Download failed: $file" }
        if ((Get-FileHash -LiteralPath "$path.download" -Algorithm SHA256).Hash -ne $sha256) {
            throw "SHA-256 mismatch: $file"
        }
        Move-Item -LiteralPath "$path.download" -Destination $path
    }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $sha256) {
        throw "SHA-256 mismatch: $file"
    }
    if (!(Test-Path -LiteralPath (Join-Path $WorkDirectory $extracted))) {
        if ($file.EndsWith('.zst')) { tar.exe -xf $path -C $WorkDirectory usr/bin }
        else { tar.exe -xf $path -C $WorkDirectory }
        if ($LASTEXITCODE) { throw "Extraction failed: $file" }
    }
}

$installer = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $installer -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Visual Studio with MSVC x64 is required.' }
Import-Module "$vs/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
$vsCmake = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake'
$cmake = Join-Path $vsCmake 'CMake/bin/cmake.exe'
$gitTools = Join-Path $GitDirectory 'usr/bin'
$bash = Join-Path $gitTools 'bash.exe'
$env:VSLANG = '1033'
$env:Path = "$WorkDirectory/usr/bin;$gitTools;$vsCmake/Ninja;$env:Path"

$ffmpegSource = Join-Path $WorkDirectory 'ffmpeg-8.1.3'
$patch = Join-Path $PSScriptRoot 'ffmpeg-matroska-skip.patch'
$git = Join-Path $GitDirectory 'cmd/git.exe'
# Check in the reverse direction first so repeated builds keep the same source tree.
$null = & $git -C $ffmpegSource apply --reverse --check $patch 2>$null
if ($LASTEXITCODE) {
    & $git -C $ffmpegSource apply $patch
    if ($LASTEXITCODE) { throw 'FFmpeg Matroska patch failed.' }
}
$ffmpegBuild = Join-Path $WorkDirectory 'ffmpeg-media-build'
$ffmpegInstall = Join-Path $WorkDirectory 'ffmpeg-media-install'
New-Item -ItemType Directory -Force -Path $ffmpegBuild | Out-Null
$configure = @'
set -e
../ffmpeg-8.1.3/configure --toolchain=msvc --arch=x86_64 --target-os=win64 \
  --disable-autodetect --disable-everything --disable-programs \
  --disable-doc --disable-debug --disable-network --disable-avdevice \
  --disable-avfilter --disable-swscale --disable-static --enable-shared \
  --enable-decoder=ac3,eac3,dca --enable-demuxer=matroska,mov --enable-protocol=file \
  --enable-swresample --extra-cflags=-MT --prefix=../ffmpeg-media-install
'@
Push-Location -LiteralPath $ffmpegBuild
try {
    [IO.File]::WriteAllText((Join-Path $ffmpegBuild 'configure-fw3.sh'), $configure.Replace([string][char]13, ''))
    if (!(Test-Path 'ffbuild/config.mak')) {
        & $bash ./configure-fw3.sh
        if ($LASTEXITCODE) { throw 'FFmpeg configure failed.' }
    }
    & $bash -c "make -j$Jobs && make install"
    if ($LASTEXITCODE) { throw 'FFmpeg build failed.' }
} finally {
    Pop-Location
}
$installedFfmpeg = Join-Path $destination 'ffmpeg'
New-Item -ItemType Directory -Force -Path $installedFfmpeg | Out-Null
Copy-Item "$ffmpegInstall/*" $installedFfmpeg -Recurse -Force

$subtitleBuild = Join-Path $WorkDirectory 'subtitle-minimal'
$subtitleInstall = Join-Path $destination 'subtitle'
$subtitleOptions = @("-DFW3_SOURCES=$WorkDirectory", '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_INSTALL_PREFIX=$subtitleInstall")
& $cmake -S (Join-Path $PSScriptRoot 'subtitle') -B $subtitleBuild -G Ninja @subtitleOptions
if ($LASTEXITCODE) { throw 'Subtitle dependency configure failed.' }
& $cmake --build $subtitleBuild --parallel $Jobs
if ($LASTEXITCODE) { throw 'Subtitle dependency build failed.' }
& $cmake --install $subtitleBuild
if ($LASTEXITCODE) { throw 'Subtitle dependency installation failed.' }

