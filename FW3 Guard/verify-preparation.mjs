// CLI-only comparison with fresh Chrome profiles and isolated loopback proxies.
import {spawn} from "node:child_process";
import {mkdtemp,rm,appendFile} from "node:fs/promises";
import {once} from "node:events";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import assert from "node:assert/strict";
const repeat=process.argv[6]==="repeat";
const [thumb, reference, rounds="3", log="build/paint.csv"]=process.argv.slice(2);
assert(/^[a-f0-9]{40}$/i.test(thumb) && reference);
async function stop(child) {
  if (child?.pid && child.exitCode===null && !child.signalCode) {
    const done=once(child,"exit");
    child.kill();
    await done;
  }
}
async function trial(mode,run) {
 const profile=await mkdtemp(join(tmpdir(),"fw3guard-prepare-"));
 let proxy,chrome;
 try {
  proxy=spawn(mode==="old"?reference:"build/Release/fw3guard.exe",["serve-inspect","*","-",thumb],
   {windowsHide:true,stdio:["ignore","pipe","inherit"],env:repeat ? process.env : {...process.env,FW3_TEST_PREP:mode}});
  const port=await Promise.race([once(proxy.stdout,"data").then(([p])=>Number(p)),once(proxy,"exit").then(()=>0)]);
  assert(port>0);
  chrome=spawn(join(process.env.ProgramFiles,"Google","Chrome","Application","chrome.exe"),
   ["--headless","--remote-debugging-pipe","--disable-background-networking","--disable-extensions","--no-first-run",
    "--user-data-dir="+profile,"--proxy-server=http://127.0.0.1:"+port,"about:blank"],
   {windowsHide:true,stdio:["ignore","ignore","ignore","pipe","pipe"]});
  const pending=new Map();
  let requests=0, reused=0;
  let id=0,buffer="";
  chrome.stdio[4].setEncoding("utf8");
  chrome.stdio[4].on("data",chunk=>{
    const frames=(buffer+chunk).split("\0"); buffer=frames.pop();
    for(const frame of frames){
      const event=JSON.parse(frame);
      pending.get(event.id)?.(event);
      if(event.method==="Network.responseReceived"){
        const {response}=event.params;
        if(response.url.startsWith("https://") && response.status===200 &&
           !response.fromDiskCache && !response.fromServiceWorker && response.connectionId){
          ++requests;
          if(response.connectionReused)++reused;
        }
      }
    }
  });
  async function send(method,params={},sessionId) {
    const cmd=++id; let timer;
    try{
      const event=await new Promise((res,rej)=>{
        timer=setTimeout(()=>rej(Error(method)),15000);
        pending.set(cmd,res);
        chrome.stdio[3].write(JSON.stringify({id:cmd,method,params,sessionId})+"\0");
      });
      assert(!event.error,JSON.stringify(event.error));
      return event.result;
    }finally{clearTimeout(timer);pending.delete(cmd)}
  }
  const {targetId}=await send("Target.createTarget",{url:"about:blank"});
  const {sessionId}=await send("Target.attachToTarget",{targetId,flatten:true});
  await send("Target.activateTarget",{targetId});
  await send("Page.enable",{},sessionId);
  if(repeat) await send("Network.enable",{},sessionId);
  const hosts=process.argv[6]==="cdn" ? ["cdnjs.com","www.jsdelivr.com"] : ["cdnjs.com","getbootstrap.com","www.python.org"];
  for (const host of hosts) for (let pass=0;pass<(repeat ? 2 : 1);++pass) {
    if(pass){
      await send("Page.navigate",{url:"about:blank"},sessionId);
      await delay(160);
    }
    requests=reused=0;
    const nav=await send("Page.navigate",{url:"https://"+host+"/"},sessionId);
    assert(!nav.errorText,nav.errorText);
    let result;
    for(let retry=0;retry<65;retry++) {
      await delay(100);
      const {result:r}=await send("Runtime.evaluate",{expression:`(()=>{
       const n=performance.getEntriesByType('navigation')[0],paint=performance.getEntriesByName('first-contentful-paint')[0];
       if(location.hostname!==${JSON.stringify(host)}||!paint||!n?.domContentLoadedEventEnd||!document.body.innerText.trim())return;
       return [n.responseStart,paint.startTime,n.domContentLoadedEventEnd,n.loadEventEnd].map(Math.round)
      })()`,returnByValue:true},sessionId);
      result=r?.value;
      if(result?.[3])break;
    }
    if(!result || (repeat && !result[3]))throw Error("missing paint or load "+host);
    if(repeat) console.error([run,mode,host,pass,requests,reused].join(","));
    const row=[run,mode,host,...result,...(repeat?[pass]:[])].join(",");
    console.log(row);
    await appendFile(log,row+"\n");
  }
  await send("Browser.close");
  await delay(200);
 }finally{
  await stop(chrome);await stop(proxy);
  await rm(profile,{recursive:true,force:true,maxRetries:8,retryDelay:250});
 }
}
const modes=repeat ? ["old","full"] : ["old","dns","full"];
for(let i=0;i<Number(rounds);i++){
 for(const mode of modes)await trial(mode,i);
 modes.push(modes.shift());
}
