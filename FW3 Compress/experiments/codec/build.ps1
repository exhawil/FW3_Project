# Run in an x64 VS Developer PowerShell with clang-cl, CMake and Ninja on PATH.
param([Parameter(Mandatory)][string]$Root, [switch]$IncludeReferences)
$ErrorActionPreference = 'Stop'
function Invoke-CheckedTool([string]$Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE) { throw "$Tool returned $LASTEXITCODE" }
}
$clang = (Get-Command clang-cl.exe).Source
$Root = [IO.Directory]::CreateDirectory($Root).FullName
Push-Location $Root
try {
    foreach ($line in Get-Content "$PSScriptRoot/pins.txt") {
        $name, $commit, $remote = $line.Split(' ')
        if (!$IncludeReferences -and $name -notin 'openzl','lz4','zstd','brotli','xz','snappy','libdeflate','lizard','zlib-ng') { continue }
        if (!(Test-Path -LiteralPath $name)) {
            Invoke-CheckedTool git @('init','-q',$name)
            Invoke-CheckedTool git @('-C',$name,'remote','add','origin',$remote)
            Invoke-CheckedTool git @('-C',$name,'fetch','--depth','1','origin',$commit)
            Invoke-CheckedTool git @('-C',$name,'checkout','-q','--detach',$commit)
        }
        if ((git -C $name rev-parse HEAD) -ne $commit -or (git -C $name status --porcelain --untracked-files=no)) {
            throw "Unexpected source in $name. Use a clean workspace."
        }
    }
    Invoke-CheckedTool git @('-C','openzl','submodule','update','--init','--depth','1','deps/zstd','deps/lz4')
    Invoke-CheckedTool cmake @('-G','Ninja','-S','openzl','-B','ozc','-DCMAKE_BUILD_TYPE=Release',
        "-DCMAKE_C_COMPILER=$clang","-DCMAKE_CXX_COMPILER=$clang",'-DOPENZL_BUILD_TOOLS=OFF',
        '-DOPENZL_BUILD_CPP=OFF','-DOPENZL_BUILD_CUSTOM_PARSERS=OFF','-DOPENZL_BUILD_EXAMPLES=OFF',
        '-DOPENZL_BUILD_CLI=OFF','-DOPENZL_INSTALL=OFF')
    Invoke-CheckedTool cmake @('--build','ozc','--target','openzl')
    Invoke-CheckedTool cmake @('-G','Ninja','-S',$PSScriptRoot,'-B','out','-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER=cl','-DCMAKE_CXX_COMPILER=cl',"-DROOT=$($Root.Replace('\','/'))")
    Invoke-CheckedTool cmake @('--build','out','--target','probe')
} finally {
    Pop-Location
}
