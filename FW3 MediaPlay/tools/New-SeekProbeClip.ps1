param(
    [Parameter(Mandatory)][string]$OutputPath,
    [switch]$FrameTags,
    [switch]$HeldRelease,
    [switch]$SeekOrder,
    [switch]$ReleaseOrder
)

$ErrorActionPreference = 'Stop'
if ($SeekOrder) {
    $video = 'color=s=2x2:r=24000/1001,format=gbrp,geq=r=16+32*mod(N\,8):g=16+32*mod(floor(N/8)\,8):b=16+32*mod(floor(N/64)\,8),scale=1920:1080:flags=neighbor:out_color_matrix=bt709,format=yuv420p'
    $options = @('-hide_banner', '-loglevel', 'error', '-n', '-f', 'lavfi', '-i', $video,
        '-f', 'lavfi', '-i', 'sine=frequency=440:sample_rate=48000', '-frames:v', '310', '-c:v', 'libx264',
        '-preset', 'ultrafast', '-g', '120', '-keyint_min', '120', '-sc_threshold', '0', '-colorspace', 'bt709',
        '-color_primaries', 'bt709', '-color_trc', 'bt709', '-color_range', 'tv', '-c:a', 'aac', '-shortest')
    & ffmpeg @options $OutputPath
    if ($LASTEXITCODE) { throw "Probe clip creation failed with exit code $LASTEXITCODE." }
    return
}
if ($HeldRelease -or $ReleaseOrder) {
    $boundary = if ($ReleaseOrder) { '109.0' } else { '110.15' }
    $video = "color=c=red:s=1280x720:r=30:d=120,drawbox=color=lime:t=fill:enable='gte(t,$boundary)'"
    if ($FrameTags) {
        $video = 'color=s=2x2:r=30:d=120,format=gbrp,geq=r=16+32*mod(N\,8):g=16+32*mod(floor(N/8)\,8):b=16+32*mod(floor(N/64)\,8),scale=1280:720:flags=neighbor:out_color_matrix=bt709,format=yuv420p'
    }
    $audio = "aevalsrc=0.125*sin(2*PI*if(lt(t\,$boundary)\,300\,900)*t):s=48000:d=120"
    $codec = if ([IO.Path]::GetExtension($OutputPath) -ieq '.mp4') {
        '-c:v', 'libx264', '-preset', 'ultrafast', '-sc_threshold', '0', '-c:a', 'aac'
    } else {
        '-c:v', 'libvpx-vp9', '-deadline', 'realtime', '-cpu-used', '8', '-threads', '6', '-c:a', 'libopus'
    }
    & ffmpeg -hide_banner -loglevel error -n -f lavfi -i $video -f lavfi -i $audio `
        @codec -g 150 -pix_fmt yuv420p -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv $OutputPath
    if ($LASTEXITCODE) { throw "Probe clip creation failed with exit code $LASTEXITCODE." }
    return
}
$paint = "drawbox=color=lime:t=fill:enable='gte(t,5)',drawbox=color=blue:t=fill:enable='gte(t,10)',drawbox=color=yellow:t=fill:enable='gte(t,15)',drawbox=color=magenta:t=fill:enable='gte(t,20)'"
if ($FrameTags) {
    $tag = 'between(N,180,193)'
    $paint += ",scale=2:2,format=gbrp,geq=r='if($tag,16,r(X,Y))':g='if($tag,32+16*(N-180),g(X,Y))':b='if($tag,220,b(X,Y))',scale=1920:1080:flags=neighbor,format=yuv420p"
}
$tone = 'aevalsrc=0.125*sin(2*PI*if(lt(t\,5)\,300\,if(lt(t\,20)\,900\,1500))*t):s=48000:d=29'
$options = @(
    '-hide_banner', '-loglevel', 'error', '-n',
    '-f', 'lavfi', '-i', 'color=c=red:s=1920x1080:r=30:d=29',
    '-f', 'lavfi', '-i', $tone, '-vf', $paint,
    '-c:v', 'libx264', '-threads', '4', '-preset', 'ultrafast',
    '-g', '60', '-keyint_min', '60', '-sc_threshold', '0', '-c:a', 'aac'
)
& ffmpeg @options $OutputPath
if ($LASTEXITCODE) { throw "Probe clip creation failed with exit code $LASTEXITCODE." }
