param([string]$Engine)
$ErrorActionPreference='Stop'
$source=Get-Content "$Engine/engine.cpp" -Raw
$needle='    return {Error::none,header+n,method,digest};'
if(!$source.Contains($needle) -or $source.IndexOf($needle) -ne $source.LastIndexOf($needle)){throw 'frame marker'}
$source='extern "C" void acceptFrame(const unsigned char*,size_t);'+[Environment]::NewLine+$source.Replace($needle,'    acceptFrame(dst.data(),header+n);'+[Environment]::NewLine+$needle)
Set-Content hprice-tracked.cpp -Value $source -Encoding utf8
