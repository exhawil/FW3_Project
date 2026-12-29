import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {readFileSync} from "node:fs";
import vm from "node:vm";

const live=process.argv[2];
const pac=live?readFileSync(live,"utf8"):execFileSync("build/astra-release/Release/FW3GuardCoreTests.exe",
  ["--download-pac"],{encoding:"utf8",windowsHide:true});
const scope={dnsDomainIs:(host,domain)=>host.endsWith(domain)};
vm.runInNewContext(pac,scope,{timeout:2000});
assert(pac.length<1024*1024);
const direct=[], proxied=[];
for (const host of Object.keys(scope.fw3Downloads)) {
  const route=scope.FindProxyForURL("https://"+host+"/",host);
  (route==="DIRECT"?direct:proxied).push(host);
}
for (const host of ["cache11-hkg1.steamcontent.com","CACHE12-HKG1.STEAMCONTENT.COM.",
  "cache10-hkg1.steamcontent.com","msedge.sf.dl.delivery.mp.microsoft.com","au.download.windowsupdate.com"]) {
  for (const scheme of ["http","https"])
    assert.equal(scope.FindProxyForURL(scheme+"://"+host+"/",host),"DIRECT",host);
}
for (const host of ["notsteamcontent.com","steamcontent.com.invalid","store.steampowered.com",
  "login.microsoftonline.com","www.epicgames.com","foo.epicgames-download1.akamaized.net",
  "other.akamaized.net","other.download.nvidia.com","doubleclick.net",
  ...(live?[]:["danger","unsafe","blocked","manual","custom","filtered"].map(x=>x+".steamcontent.com"))])
  assert.match(scope.FindProxyForURL("https://"+host+"/",host),/^PROXY /,host);
if (!live) assert.deepEqual(proxied.sort(),["download.epicgames.com","fastly-download.epicgames.com"]);
console.log({direct:direct.length,proxied,bytes:pac.length});
