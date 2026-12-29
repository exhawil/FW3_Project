# Run from an x64 VS developer shell with Python 3. Keep the test window uncovered.
param([ValidateRange(2,31)][int]$Steps=12,[string]$Release="$PSScriptRoot/build/release/Release",
    [ValidateRange(0,5000)][int]$NextDelayMs=200)
$ErrorActionPreference='Stop'
$exe=(Resolve-Path "$Release/FW3MailClient.exe").Path
$cli=(Resolve-Path "$Release/fw3mail.exe").Path
$cpu=[Diagnostics.PerformanceCounter]::new('Processor','% Processor Time','_Total')
$work=(New-Item -ItemType Directory -Path "$PSScriptRoot/build/preview-$([guid]::NewGuid())").FullName
Push-Location $work
try{
& cl /nologo /O2 /EHsc /std:c++20 "$PSScriptRoot/preview_latency.cpp" /Femeasure.exe /link user32.lib d3d11.lib dxgi.lib
if($LASTEXITCODE){throw 'Probe build failed'}
@'
from pathlib import Path
from email.message import EmailMessage
from email import policy
import datetime,subprocess,sys,struct,zlib
cli,d=sys.argv[1:]
def chunk(kind,payload):
 return struct.pack(">I",len(payload))+kind+payload+struct.pack(">I",zlib.crc32(kind+payload))
def picture(c,level=6):
 return b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",960,540,8,2,0,0,0))+chunk(b"IDAT",zlib.compress((b'\0'+bytes.fromhex(c)*960)*540,level))+chunk(b"IEND",b"")
d=Path(d)
for kind in ['local','cid','recent','mixed','composed']:
 path=d/(kind+'.fw3mail')
 if path.exists():raise RuntimeError("Use a new fixture directory")
 for i in range(2 if kind=='recent' else 32):
  t=datetime.datetime(2026,9,1,16,0,0,tzinfo=datetime.timezone.utc)-datetime.timedelta(seconds=i*30)
  m=EmailMessage(policy=policy.SMTP)
  m['Subject']='HTML preview %s %02d'%(kind,i)
  m['From']='Someone <test%d@example.invalid>'%i;m['To']='qa@example.invalid'
  m['Date']=t;m['Message-ID']='<%s-%d@invalid>'%(kind,i)
  c='11ee44' if i==0 else 'ee1144' if kind=='recent' else '%06x'%(0x100000+i*9217)
  m.set_content('HTML body test %d'%i)
  html='<html xmlns="http://www.w3.org/TR/REC-html40"><head><meta http-equiv="Content-Type" content="text/html; charset=utf-8"><style>v\\:*{behavior:url(#default#VML)}</style><style>body{margin:0;font:14px sans-serif}</style></head><body>'
  if kind=='composed':html+='<!--FW3 Document Edit-->'
  with_cid=kind in ('cid','mixed','composed')
  html+=('<img src="cid:photo" alt="image">' if with_cid else '<div style="background:#'+c+';height:80px">Preview %d</div>'%i)
  if kind=='mixed':html+='<img src="https://example.invalid/blocked.png" alt="remote">'
  html+='<p>Meeting agenda and shipping schedules for today. This is item %d.</p>'%i*90
  html+='<script>document.body.innerHTML="script ran"</script></body></html>'
  m.add_alternative(html,subtype='html')
  if with_cid:
   # The second mixed message exceeds the inline budget and exercises streaming.
   png=picture(c,0 if kind=='mixed' and i==1 else 6)
   m.get_payload()[1].add_related(png,maintype='image',subtype='png',cid='<photo>',filename='photo.png',disposition='inline')
  (d/'last.eml').write_bytes(m.as_bytes())
  subprocess.run([cli,'--store',path,'import',d/'last.eml','Inbox'],check=True,stdout=subprocess.DEVNULL)
 print(kind)
'@ | python -X utf8 - $cli $work
if($LASTEXITCODE){throw 'Test import failed'}
# First row is the first open. In recent, the second row also opens a new message.
"RGB  present_ms  observed_ms  old_frames_after_gap  cpu_percent_since_previous_sample  lost_after_present"
foreach($case in @('local','cid','recent','mixed','composed')){
$case

$qa=Join-Path $work ($case+".fw3mail")
$p=Start-Process -FilePath $exe -ArgumentList ('--store "'+$qa+'"') -PassThru
try{
$null=$p.WaitForInputIdle(5000)
Start-Sleep -Milliseconds 750
$deadline=[Diagnostics.Stopwatch]::StartNew()
do {
    $p.Refresh()
    if($p.HasExited){throw "Mail client exited before the window was ready"}
    $h=$p.MainWindowHandle
    if($h -and $p.MainWindowTitle.EndsWith([IO.Path]::GetFileName($qa))){break}
    if($deadline.ElapsedMilliseconds -gt 5000){throw "Mailbox window not available"}
    Start-Sleep -Milliseconds 50
}while($true)
"$exe $h"
$null=$cpu.NextValue()
$mode = if($case -eq 'recent') { @() } else { @('new',$NextDelayMs) }
$rows = & "$work/measure.exe" $h $Steps @mode
$load = [int]$cpu.NextValue()
$rows
if($LASTEXITCODE){throw "Pixel check failed ($LASTEXITCODE)"}
$skip = if($case -eq 'recent'){2}else{1}
$times = @($rows | Select-Object -Skip $skip | ForEach-Object {
    [double]::Parse(($_ -split ' ')[1],[Globalization.CultureInfo]::InvariantCulture)
} | Sort-Object)
$count = $times.Count
$reappeared = @($rows | Where-Object { [int](($_ -split ' ')[3]) -gt 0 }).Count
$lost = @($rows | Where-Object { [int](($_ -split ' ')[5]) -gt 0 }).Count
"previous_body_reappeared=$reappeared  new_body_disappeared=$lost"
$median = ($times[($count-1) -shr 1]+$times[$count -shr 1])/2
"cpu $load%  n=$count  median=$median ms  p95=$($times[[Math]::Ceiling(0.95*$count)-1]) ms  max=$($times[-1]) ms"
}finally{
    $p.Refresh()
    if(!$p.HasExited){
        $null=$p.CloseMainWindow()
        if(!$p.WaitForExit(5000)){Write-Warning "Test process $($p.Id) is still closing"}
    }
    $p.Dispose()
}
}
}finally{
    Pop-Location
    $cpu.Dispose()
}
