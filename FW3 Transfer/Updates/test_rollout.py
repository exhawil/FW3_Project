"""Run with python3 on the build server. Only temporary credentials and local files."""
import hashlib, hmac, os, pathlib, shutil, subprocess, tempfile, time, sys
P=pathlib.Path
sha=lambda data:hashlib.sha256(data).hexdigest()
def call(payload,status=200):
    req=b'POST /publish HTTP/1.1\r\nContent-Length: %d\r\n\r\n'%len(payload)+payload
    out=subprocess.check_output(['./ingest'],input=req)
    assert out.startswith(b'HTTP/1.1 %d '%status),out[:70]
    return out.split(b'\r\n\r\n')[1]
def command(op,arg='-',key=None,body=b'',status=200):
    key=key or admin
    stamp=str(time.time_ns()//100)
    header=f'FW3P2 {sha(public.read_bytes())} {stamp} {sha(key)} {op} {arg}\n'
    if body: header+=f'FW3Transfer 1.4.193 {len(body)} {sha(body)}\n'
    header=(header+'\n').encode()
    sig=hmac.digest(key,header,'sha256').hex().encode()
    return call(sig+b'\n'+header+body,status),stamp
def report(state):
    return call(f'observer\nreport {secret} LAB pc {sha(trial.read_bytes())}\nFW3Transfer 1.4.193 {state}\n\n'.encode())
src=P.cwd()
sample=P(sys.argv[1]).read_bytes()
with tempfile.TemporaryDirectory() as work:
    os.chdir(work)
    for n in ('ingest','publish.sh','renew.sh'): shutil.copy(src/n,n)
    for n in ('reports','keys','grants','public','input'): P(n).mkdir()
    P('announce.sh').write_text('echo announced >> broadcasts\n')
    admin=os.urandom(32)
    P('keys/admin.key').write_bytes(admin)
    subprocess.run('openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=Test -addext extendedKeyUsage=codeSigning -keyout keys/release.key -out keys/release.crt 2>/dev/null',shell=True,check=True)
    public=P('public/catalog.p7m')
    trial=P('trial/catalog.p7m')
    data=''
    for app in ['FW3Transfer']+['FW3Test'+str(i) for i in range(13)]:
        data+=f'{app} 1.4.192 {sha(sample)}\n'
        P('input/'+app+'-Setup.msi').write_bytes(sample)
    P('input/release.txt').write_text(data)
    subprocess.run(['bash','publish.sh','input',sha(data.encode()),'0'*64],check=True,stdout=subprocess.DEVNULL)
    assert command('check')[0]==b'admin'
    device='a'*64
    ident,t=command('grant',device)
    key=hmac.digest(admin,f'grant {device} {t}'.encode(),'sha256')
    assert sha(key)==ident.decode()
    assert command('check',key=key)[0]==b'publisher'
    command('dashboard',key=key,status=403)
    command('revoke',ident.decode())
    command('check',key=key,status=403)
    print('PASS grant, restricted delegation, revocation')
    secret=os.urandom(32).hex()
    pilot=sha(secret.encode())
    call(f'observer\nreport {secret} LAB pc {sha(public.read_bytes())}\nFW3Transfer 1.4.192 ok\n\n'.encode())
    initial=public.read_bytes()
    for outcome in ['failed','ok']:
        assert command('publish',pilot,body=sample)[0]==b'testing'
        assert public.read_bytes()==initial
        assert call(f'observer\nfetch {secret} LAB pc -\n\n'.encode())==trial.read_bytes()
        assert report('waiting')==b'waiting'
        assert public.read_bytes()==initial
        if outcome=='failed':
            assert report('failed')==b'blocked'
            assert public.read_bytes()==initial
            command('cancel',pilot)
        else:
            candidate=trial.read_bytes()
            assert report('ok')==b'ok'
            assert public.read_bytes()==candidate and not trial.exists()
    print('PASS staged upload, unchanged public release, deferred, abort, cancellation, promotion')
    assert b'200 OK' in subprocess.check_output(['./ingest'],input=b'GET /catalog.p7m HTTP/1.1\r\n\r\n')
    old=subprocess.check_output('openssl cms -verify -binary -inform DER -noverify -in public/catalog.p7m',shell=True)
    P('expired').write_bytes(b'FW3-1 1 2\n'+old.split(b'\n',1)[1])
    subprocess.run('openssl cms -sign -binary -nodetach -in expired -signer keys/release.crt -inkey keys/release.key -outform DER -out public/catalog.p7m',shell=True,check=True)
    os.utime(public,(1,1))
    subprocess.check_output(['./ingest'],input=b'GET /catalog.p7m HTTP/1.1\r\n\r\n')
    fresh=subprocess.check_output('openssl cms -verify -binary -inform DER -noverify -in public/catalog.p7m',shell=True)
    assert fresh.split(b'\n',1)[1]==old.split(b'\n',1)[1] and int(fresh.split()[2])>time.time()
    print('PASS expired catalog renewal with identical entries')
