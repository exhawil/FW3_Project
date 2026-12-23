import assert from "node:assert/strict";
import {setTimeout as delay} from "node:timers/promises";

// Run only against an empty local training database and disposable browser profiles.
export async function verifyReview({send,attach,until,id,page,changeSwitch}) {
  assert.equal(id,"lkoidmmmmdjpinbjckmfcfhcckjkigkh");
  const {sessionId}=await send("Target.attachToTarget",{targetId:page.targetId,flatten:true});
  const request=(method,args={})=>send(method,args,sessionId);
  const evaluate=page.evaluate;
  async function popup(){
    await send("Target.activateTarget",{targetId:page.targetId});
    const {targetInfos}=await send("Target.getTargets",{filter:[{type:"tab"},{exclude:true}]});
    const tab=targetInfos.find(t=>t.url===page.url);
    await send("Extensions.triggerAction",{id,targetId:tab.targetId});
    const target=await until(async()=> (await send("Target.getTargets")).targetInfos.find(t=>t.url.endsWith(id+"/popup.html")));
    const p=await attach(target.targetId);
    await until(()=>p('!!document.getElementById("learn") && !document.getElementById("learn").textContent.includes("확인 중")'));
    const label=await p('document.getElementById("learn").textContent');
    console.log(label);
    assert.equal(await p('document.querySelector("#pick").disabled'),false,label);
    return p;
  }
  async function click(x,y){
    for(const type of ["mousePressed","mouseReleased"])
      await request("Input.dispatchMouseEvent",{type,x,y,button:"left",clickCount:1});
  }
  async function button(attr,value){
    function find(node){
      const a=node.attributes??[];
      if(a.includes(attr)&&a[a.indexOf(attr)+1]===value) return node;
      for(const child of [...(node.children??[]),...(node.shadowRoots??[])]) {
        const match=find(child); if(match)return match;
      }
    }
    const node=await until(async()=>find((await request("DOM.getDocument",{pierce:true,depth:-1})).root));
    assert(!node.attributes.includes("disabled"),value);
    const {model}=await request("DOM.getBoxModel",{nodeId:node.nodeId});
    await click((model.border[0]+model.border[4])/2,(model.border[1]+model.border[5])/2);
  }
  const overlay=()=>evaluate('!!document.documentElement.querySelector(":scope > div")');
  const hidden=selector=>evaluate('getComputedStyle(document.querySelector("'+selector+'")).display==="none"');
  async function mark(selector,action,parent=false,first=false){
    const p=await popup();
    if(first)assert.match(await p('document.querySelector("#learn").textContent'),/광고 0 · 정상 0/);
    await p('document.querySelector("#pick").click();undefined').catch(()=>{});
    await until(overlay);
    if (await evaluate('!document.querySelector("'+selector+'").getClientRects().length'))
      await button("id","reveal");
    const [x,y]=await evaluate('(()=>{let r=document.querySelector("'+selector+'").getBoundingClientRect();return [r.x+r.width/2,r.y+r.height/2]})()');
    await click(x,y);
    if(parent && first) {
      await request("Input.dispatchMouseEvent",{type:"mouseWheel",x,y,deltaX:0,deltaY:80});
      await delay(150);
      await until(async()=>{
        const doc=await request("DOM.getDocument",{pierce:true,depth:-1});
        return /section · [^"]+NPU [0-9]+점/.test(JSON.stringify(doc));
      });
    } else if(parent) await button("id","parent");
    await button("data-label",action);
    await until(async()=>!await overlay());
    await delay(250);
  }
  await mark("#creative","ad",true,true);
  await until(()=>hidden("#slot"));
  await request("Page.reload");
  await delay(600);
  await until(()=>hidden("#slot"));
  assert.equal(await hidden("#story"),false);
  await evaluate('document.querySelector("#slot").replaceWith(document.querySelector("#slot").cloneNode(true));document.querySelector("#slot").style.removeProperty("display");true');
  await until(()=>hidden("#slot"));
  await changeSwitch(id,page,"#exception",true);
  await until(async()=>!await hidden("#slot"));
  await changeSwitch(id,page,"#exception",false);
  await until(()=>hidden("#slot"));
  await mark("#creative","reset",true);
  assert.equal(await hidden("#slot"),false);
  for(const s of ["#creative","#frame"]){
    await mark(s,"ad");
    await until(()=>hidden(s));
    await mark(s,"normal");
    assert.equal(await hidden(s),false);
    await mark(s,"reset");
  }
  const p=await popup();
  assert.match(await p('document.querySelector("#learn").textContent'),/광고 0 · 정상 0/);
  console.log("PASS section, revisit, exception, image, iframe, normal and undo");
}
