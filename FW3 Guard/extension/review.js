(() => {
  "use strict";
  const candidates = "img,iframe,section,div,video,a,aside,figure,ins,article,object,picture";
  // Scope exclusions to controls and their containers, including hidden login dialogs.
  const fields = 'input:not([type="hidden"]),textarea,select,[contenteditable]:not([contenteditable="false"]),[role="textbox"]';
  const sensitive = 'input[type="password"],[autocomplete*="cc-" i],[autocomplete~="one-time-code" i],iframe:is([src*="payment" i],[src*="checkout" i],[src*="login" i],[src*="stripe.com" i])';
  const excluded = `form,[role="form"],${fields},${sensitive},:is(dialog,[role="dialog"],[aria-modal="true"],fieldset):has(${sensitive})`;
  const containsField = `${fields},${sensitive}`;
  const send = (action,rows) => chrome.runtime.sendMessage({action,rows}).catch(() => ({ok:false}));
  const civitai = /^(www\.)?civitai\.(red|com)$/.test(location.hostname);
  const slot = "[data-ad-slot],[data-ad-unit],ins.adsbygoogle";
  const banner = "img,iframe,video";
  const formats = [[300,250],[300,600],[160,600],[728,90],[970,90],[970,250],[320,50],[320,100]];
  let siteSheet, siteObserver, siteRevision=0;
  function checkBanner(el) {
    if (!el.matches(banner)) return;
    el.removeAttribute("data-fw3-banner");
    if (!valid(el) || el.closest("article,.ProseMirror,[data-lexical-editor]")) return;
    const link=el.closest("a[href]");
    const dest=resource(link || el);
    const external=dest && dest.hostname!==location.hostname && !/(^|\.)civitai\.(red|com)$/i.test(dest.hostname);
    const promo=/your ad could be here/i.test(el.getAttribute("alt") || "") ||
      (dest && /^\/(advertise|advertising|ads)(\/|$)/i.test(dest.pathname));
    if (!promo && !(external && (link || el.matches("iframe"))) &&
        !el.closest('[style*="position: fixed"],[style*="position:fixed"],.fixed')) return;
    const w=el.naturalWidth || el.width, h=el.naturalHeight || el.height;
    const rect=el.getBoundingClientRect();
    if (promo || formats.some(([x,y]) => (w>=x && Math.abs(h-w*y/x)<=1) ||
        (Math.abs(rect.width-x)<=1 && Math.abs(rect.height-y)<=1)))
      el.setAttribute("data-fw3-banner","");
  }
  function bannerLoaded(e) {
    if (e.target instanceof Element && e.target.matches(banner)) {
      checkBanner(e.target);
      if (ready && !editing) revisitRow(e.target.parentElement);
    }
  }
  // ResizeObserver runs after layout but before paint. Preserve dimensions for scoring.
  const pendingRows=new Map();
  function releaseRow(el) {
    clearTimeout(pendingRows.get(el));
    pendingRows.delete(el);
    el.removeAttribute("data-fw3-pending");
  }
  const rowsObserver=civitai && new ResizeObserver(entries=>{
    const batch=[];
    for (const {target:el,borderBoxSize:[box]} of entries) {
      rowsObserver.unobserve(el);
      if (!siteSheet || editing || !box || box.inlineSize<728 || Math.abs(box.blockSize-250)>1 ||
          pendingRows.size>=16 || pendingRows.has(el) || hidden.has(el) || !valid(el) || !wideBanner(el)) continue;
      const desc=describe(el);
      const timer=setTimeout(()=>{
        releaseRow(el);
        if (ready && !editing && valid(el)) visible.observe(el);
      },650);
      pendingRows.set(el,timer);
      el.setAttribute("data-fw3-pending","");
      batch.push({el,desc,timer});
    }
    if (!batch.length) return;
    send("scan",batch.map(x=>x.desc)).then(reply=>{
      batch.forEach(({el,desc,timer},i)=>{
        if (pendingRows.get(el)!==timer) return;
        releaseRow(el);
        if (!reply.ok || editing || !valid(el) || identity(el)!==desc.key) return;
        applyScore(el,reply,i);
      });
    });
  });
  async function updateSiteStyle() {
    const revision=++siteRevision;
    if (revision===1 && !chrome.extension.inIncognitoContext) setSiteStyle(true);
    const state=await send("siteStyle");
    if (revision===siteRevision) setSiteStyle(!!state.ok);
  }
  function setSiteStyle(enabled) {
    if (!!siteSheet===enabled) return;
    if (!enabled) {
      rowsObserver.disconnect();
      for (const el of pendingRows.keys()) releaseRow(el);
      siteObserver.disconnect();
      document.removeEventListener("load",bannerLoaded,true);
      document.adoptedStyleSheets=document.adoptedStyleSheets.filter(s=>s!==siteSheet);
      siteSheet=null;
      for (const el of document.querySelectorAll("[data-fw3-banner]")) el.removeAttribute("data-fw3-banner");
      return;
    }
    siteSheet=new CSSStyleSheet();
    siteSheet.replaceSync(`:is(${slot},[data-fw3-banner],a:has(> [data-fw3-banner],> picture > [data-fw3-banner])):not(:has(input,textarea,select,form,video[controls])){display:none!important}`);
    siteSheet.insertRule("[data-fw3-pending]{visibility:hidden!important}");
    document.adoptedStyleSheets.push(siteSheet);
    const inspect=root=>{
      if (root.nodeType!==1) return;
      const inspectOne=el=>{
        if (el.matches("div")) rowsObserver.observe(el,{box:"border-box"});
        else checkBanner(el);
      };
      inspectOne(root);
      for (const el of root.querySelectorAll("div,"+banner)) inspectOne(el);
      for (let el=root.parentElement,i=0;el && i<4;i++,el=el.parentElement)
        if (el.matches("div")) rowsObserver.observe(el,{box:"border-box"});
    };
    siteObserver=new MutationObserver(records=>{
      for (const rec of records) {
        if (rec.type==="attributes") inspect(rec.target);
        else for (const child of rec.addedNodes) inspect(child);
      }
    });
    document.addEventListener("load",bannerLoaded,true);
    siteObserver.observe(document,{childList:true,subtree:true,attributes:true,attributeFilter:["src","href","alt","srcset"]});
    if (document.body) inspect(document.body);
  }
  // Player overlays can appear after a seek or navigation. CSS handles them without polling or AI.
  const youtube = ["www.youtube.com","youtube.com","m.youtube.com","www.youtube-nocookie.com"].includes(location.hostname);
  let shoppingSheet, currentCss="", styleRevision=0;
  async function updateShoppingStyle() {
    const revision=++styleRevision;
    const state=await send("shoppingStyle");
    if (revision!==styleRevision) return;
    const selectors = state.ok ? [
      state.ads && ".ytp-timely-shelf-overlay,.ytp-featured-product,yt-shopping-timely-shelf-content-view-model,#movie_player #shopping-timely-shelf",
      state.shorts
    ].filter(Boolean).join(",") : "";
    if (currentCss===selectors) return;
    currentCss=selectors;
    if (selectors) {
      if (!shoppingSheet) {
        shoppingSheet=new CSSStyleSheet();
        document.adoptedStyleSheets.push(shoppingSheet);
      }
      shoppingSheet.replaceSync(selectors+"{display:none!important}");
    } else {
      const index=document.adoptedStyleSheets.indexOf(shoppingSheet);
      if (index>=0) document.adoptedStyleSheets.splice(index,1);
      shoppingSheet=null;
    }
  }
  const clamp = x => Math.min(1,Math.max(0,x));
  const tag = node => node.localName;
  const safeToken = value => value && value.length<64 && !/\d{5}|[0-9a-f]{12}/i.test(value);
  function resource(node) {
    const src = node.currentSrc || node.src || node.href || node.data;
    if (typeof src !== "string" || !/^https?:/.test(src)) return null;
    try { return new URL(src); } catch { return null; }
  }
  // Anchored slots survive rotating creatives. Unanchored media use a resource path
  // instead of hiding unrelated images at the same list index.
  function identity(el) {
    const anchor=el.closest("[data-ad-slot],[data-ad-unit]");
    const unit=anchor?.dataset.adSlot || anchor?.dataset.adUnit;
    if (unit && unit.length<=80 && /^[\w./:-]+$/.test(unit))
      return JSON.stringify(["ad-slot",unit,tag(el)]);
    const path = [];
    let node = el;
    for (let i=0; node && node !== document.body && i<7; ++i,node=node.parentElement) {
      if (safeToken(node.id)) {
        path.unshift([tag(node),node.id]);
        return JSON.stringify(path);
      }
      const cls = [...node.classList].filter(safeToken).sort().slice(0,3);
      let index=0;
      for (let sib=node.previousElementSibling; sib; sib=sib.previousElementSibling)
        if (sib.localName === node.localName) ++index;
      path.unshift([tag(node),cls,index]);
    }
    const url = resource(el);
    if (url) return JSON.stringify([tag(el),url.origin,url.pathname.slice(0,1024)]);
    return JSON.stringify([location.pathname.slice(0,512),path]);
  }
  function describe(el) {
    const r=el.getBoundingClientRect(), w=Math.round(r.width), h=Math.round(r.height);
    const url=resource(el), link=el.closest("a") || el.querySelector("a[href]");
    const words = (el.id+" "+el.className+" "+(url?url.hostname+url.pathname:"")).toLowerCase().split(/[^a-z0-9]+/);
    const alt=(el.getAttribute("alt") || "")+" "+(el.getAttribute("aria-label") || "");
    const style=getComputedStyle(el);
    const x = [!!url && url.hostname!==location.hostname, w>0 && h>0, w/1024, h/1024, w/Math.max(1,h)/10,
      w<48 || h<20, w===h, ["468x60","728x90","300x250","300x600","160x600","320x50","320x100","970x90","970x250"].includes(w+"x"+h),
      ["ad","advertisement","adslot","adserver"].some(t=>words.includes(t)), words.includes("ads"),words.includes("advertising"),
      words.includes("sponsor") || words.includes("sponsored"), words.includes("banner"), words.includes("banners"),
      words.includes("logo"), words.includes("icon"), words.includes("button"),
      tag(el)==="iframe", el.matches("div,aside,section,article"), el.matches("video,object"),
      ["fixed","sticky"].includes(style.position), style.position==="absolute",
      !!link && resource(link)?.hostname!==location.hostname, w*h/Math.max(1,innerWidth*innerHeight),
      /광고|스폰서|\b(ad|advertisement|sponsored)\b/i.test(alt), /banner/i.test(alt),
      r.left/innerWidth,(r.top+scrollY)/Math.max(1,document.documentElement.scrollHeight),
      el.childElementCount/10, (el.parentElement?.childElementCount || 0)/20, !!link, el.matches("img,picture")];
    return {key:identity(el),vector:Uint8Array.from(x,v=>Math.round(clamp(Number(v))*255)).toHex()};
  }

  let host, shadow, selected, row, stack=[], level=0, editing=false, busy=false, generation=0;
  let stamp="", auto=false, pinned=false, ready=false, scanning=false, scheduled=false, running=0;
  const hidden = new Map(), scores = new WeakMap(), queue=new Set();
  // Civitai centers a single creative in a full-width, fixed-height row.
  function wideBanner(el) {
    if (!civitai || !el.matches("div") ||
        el.closest("article,header,nav,dialog,[role=dialog],.ProseMirror,[data-lexical-editor]")) return false;
    const {width,height}=el.getBoundingClientRect();
    if (width<728 || Math.abs(height-250)>1 || el.childElementCount>5 ||
        el.querySelector("form,button,video,canvas,article,h1,h2,h3,[role=button]") ||
        el.textContent.trim().length>24) return false;
    const media=el.querySelectorAll("img,iframe");
    if (media.length>1) return false;
    const link=el.closest("a[href]") || el.querySelector("a[href]");
    if (link && /^\/(models|images|posts|user|articles|collections)(\/|$)/i.test(link.pathname)) return false;
    if (!media.length) return getComputedStyle(el).backgroundImage.includes("url(");
    const rect=media[0].getBoundingClientRect();
    return media[0].hasAttribute("data-fw3-banner") ||
      (rect.width>=600 && Math.abs(rect.height-250)<=2);
  }
  function decision(el,{score,label,personal}) {
    if (label===1) return "rule";
    if (label===2) return "정상 지정";
    if (score>=995 && wideBanner(el)) return "banner";
    if (!auto) return "개인 모델 자동 숨김 꺼짐";
    if (!personal) return "개인 모델 검증 전";
    if (score<950) return "기준 점수 미만";
    if (!el.matches("img,iframe,ins") || el.closest("main article,form") ||
        el.getBoundingClientRect().width>=innerWidth*.95) return "자동 숨김 대상 밖";
    return "model";
  }
  function applyScore(el,reply,i) {
    const [score,label,code]=reply.scores[i];
    const result={score,label,code,personal:reply.personal};
    scores.set(el,result);
    const reason=decision(el,result);
    if (["rule","banner","model"].includes(reason)) hide(el,reason);
  }
  function hide(el,reason) {
    if (hidden.has(el) || !valid(el) || el.contains(document.activeElement) ||
        el.querySelector("input,textarea,[contenteditable=true]")) return;
    const observer=new MutationObserver(()=>{
      if (el.isConnected && valid(el) && el.style.display!=="none")
        el.style.setProperty("display","none","important");
    });
    hidden.set(el,{display:el.style.getPropertyValue("display"),priority:el.style.getPropertyPriority("display"),reason,observer});
    el.style.setProperty("display","none","important");
    observer.observe(el,{attributes:true,attributeFilter:["style"]});
  }
  function restore() {
    for (const [el,old] of hidden) {
      old.observer.disconnect();
      if (el.style.display==="none") el.style.setProperty("display",old.display,old.priority);
      if (siteSheet && el.isConnected && el.matches("div")) rowsObserver.observe(el,{box:"border-box"});
    }
    hidden.clear();
  }
  function valid(el) {
    return el.isConnected && el.matches(candidates) && el !== host && !el.contains(host) &&
      !el.closest(excluded) && !el.querySelector(containsField);
  }
  function enqueue(el) {
    if (queue.size<2048 && !hidden.has(el)) queue.add(el);
    if (!scheduled && !scanning && queue.size) {
      scheduled=true;
      requestIdleCallback(process,{timeout:500});
    }
  }
  const visible = new IntersectionObserver(records => {
    for (const e of records) if(e.isIntersecting) {visible.unobserve(e.target); enqueue(e.target);}
  },{rootMargin:"200px"});
  function track(root) {
    if (root.nodeType!==1 || root===host) return;
    if (root.matches(candidates)) visible.observe(root);
    for(const el of root.querySelectorAll(candidates)) visible.observe(el);
  }
  function revisitRow(node) {
    for (let i=0;node && i<4;i++,node=node.parentElement)
      if (node.matches("div") && scores.get(node)?.score>=995 && !hidden.has(node)) visible.observe(node);
  }
  const changes=new MutationObserver(records=>{
    for (const rec of records) {
      if (civitai) revisitRow(rec.target);
      if (rec.type==="attributes") {
        if (rec.target.matches(candidates)) visible.observe(rec.target);
      } else {
        for(const el of rec.addedNodes) track(el);
        for(const el of rec.removedNodes) if(el.nodeType===1) {
          visible.unobserve(el);
          for (const child of el.querySelectorAll(candidates)) visible.unobserve(child);
        }
      }
    }
    for (const [el,old] of hidden) {
      if (!valid(el) || (old.reason==="banner" && el.querySelector("button,article,video,h1,h2,h3,a[href^='/models/']"))) {
        old.observer.disconnect();
        if (el.style.display==="none") el.style.setProperty("display",old.display,old.priority);
        hidden.delete(el);
      }
    }
  });
  function stopScan() {
    ++generation;
    changes.disconnect(); visible.disconnect(); queue.clear();
  }
  function startScan() {
    if (!ready || editing || document.hidden || !document.body) return;
    track(document.body);
    changes.observe(document.body,{childList:true,subtree:true,attributes:true,attributeFilter:["src","id","data-src","type","autocomplete","contenteditable","role","aria-modal"]});
  }
  async function process(deadline) {
    scheduled=false;
    if (scanning || editing || !ready || document.hidden || !queue.size) return;
    const batch=[], gen=generation;
    for (const el of queue) {
      queue.delete(el);
      if (pendingRows.has(el) || !valid(el)) continue;
      const r=el.getBoundingClientRect();
      if (r.width<8 || r.height<8) continue;
      batch.push([el,describe(el)]);
      if (batch.length>=64 || (!deadline.didTimeout && deadline.timeRemaining()<3) || (deadline.didTimeout && batch.length>=12)) break;
    }
    if (batch.length) {
      scanning=true;
      const reply=await send("scan",batch.map(x=>x[1]));
      scanning=false;
      if (gen===generation && !editing) {
        if (!reply.ok) {ready=false;stopScan();restore();return;}
        batch.forEach(([el,desc],i)=>{
          if (!valid(el) || identity(el)!==desc.key) return;
          applyScore(el,reply,i);
        });
      }
    }
    if (queue.size && !scheduled) {scheduled=true;requestIdleCallback(process,{timeout:500});}
  }
  const get=id=>shadow.getElementById(id);
  function text(msg) { if(shadow) get("detail").textContent=msg; }
  function draw() {
    if (!selected?.isConnected) return;
    const r=selected.getBoundingClientRect();
    Object.assign(get("outline").style,{left:r.left+"px",top:r.top+"px",width:r.width+"px",height:r.height+"px"});
    if (pinned) return;
    const bar=get("bar"), height=bar.offsetHeight+10;
    Object.assign(bar.style,{left:Math.max(8,Math.min(innerWidth-bar.offsetWidth-8,r.left))+"px",
      top:Math.max(8,r.top>height?r.top-height:Math.min(innerHeight-height,r.bottom+8))+"px"});
  }
  function select(index) {
    level=Math.min(stack.length-1,Math.max(0,index));
    selected=stack[level];
    if(!selected || !valid(selected)) {row=null;text("선택 영역이 바뀌었습니다. 다시 선택하세요.");return;}
    row=describe(selected);
    const r=selected.getBoundingClientRect(), score=scores.get(selected);
    const info=tag(selected)+" · "+Math.round(r.width)+"×"+Math.round(r.height);
    const explain=s=>{
      if (s.label) return (s.label===1?"광고 지정":"정상 지정")+(s.code?" #"+s.code:"");
      const reason=decision(selected,s);
      return "NPU "+Math.round(s.score/10)+"점 · "+
        (reason==="banner"?"사이트 배너 숨김 대상":reason==="model"?"자동 숨김 대상":reason);
    };
    text(info+" · "+(score?explain(score):"분석 중…"));
    get("parent").disabled=level===stack.length-1;
    get("child").disabled=!level;
    for(const b of shadow.querySelectorAll("[data-label]")) b.disabled=false;
    draw();
    const current=row;
    send("scan",[row]).then(result=>{
      if(row!==current || !result.ok || busy) return;
      const [value,label,code]=result.scores[0];
      scores.set(selected,{score:value,label,code,personal:result.personal});
      text(info+" · "+explain(scores.get(selected)));
    });
  }
  function point(e) {
    if (!e.isTrusted || busy || e.button!==0 || e.target!==get("shield")) return;
    stack=choicesAt(e);
    if(stack.length) select(0);
    else {
      selected=row=null;
      get("outline").style.width="0";
      for (const b of shadow.querySelectorAll("[data-label],#parent,#child")) b.disabled=true;
      text("선택할 수 없는 영역입니다. 입력 폼 밖의 요소를 선택하세요.");
    }
  }
  function choicesAt(e) {
    const target=document.elementsFromPoint(e.clientX,e.clientY).find(el=>el!==host && el!==document.body && el!==document.documentElement);
    const result=[];
    if (!target || target.closest(excluded)) return result;
    for(let el=target;el && el!==document.body;el=el.parentElement)
      if(valid(el)) result.push(el);
    return result;
  }
  function close() {
    editing=false;
    row=null;selected=null;stack=[];
    window.removeEventListener("keydown",key,true);
    window.removeEventListener("resize",draw);
    window.removeEventListener("scroll",draw,true);
    host?.remove();host=shadow=null;
    startScan();
  }
  function key(e) {
    if (e.key==="Escape" && !busy) {e.stopImmediatePropagation(); close();}
  }
  async function mark(action) {
    if (!row || busy || !selected?.isConnected) return;
    if (!valid(selected) || identity(selected)!==row.key) {text("페이지가 바뀌었습니다. 다시 선택하세요.");return;}
    busy=true;
    const el=selected;
    const result=await send(action,[row]);
    busy=false;
    if(!editing) return;
    if(!result.ok) {text("저장 실패 · Guard AI 연결을 확인하세요.");return;}
    if(action==="ad") hide(el,"rule");
    else scores.delete(el);
    close();
  }
  function open() {
    if (editing || !ready || !document.body) return false;
    for (const el of pendingRows.keys()) releaseRow(el);
    stopScan();editing=true;pinned=false;
    host=document.createElement("div");
    host.dataset.fw3Review="";
    host.style.cssText="all:initial!important;position:fixed!important;inset:0!important;z-index:2147483647!important;display:block!important";
    shadow=host.attachShadow({mode:"closed"});
    shadow.innerHTML=`<style>
      *{box-sizing:border-box;font:14px 'Segoe UI','Malgun Gothic',sans-serif;color:white}
      #shield{position:fixed;inset:0;cursor:crosshair;background:#1437440a}
      #outline{pointer-events:none;position:fixed;border:3px solid #35baa6;background:#35baa61c;border-radius:5px}
      #bar{position:fixed;top:16px;left:16px;max-width:calc(100vw - 16px);padding:12px 14px;background:#143744;
        border:1px solid #6bd6c3;border-radius:12px;box-shadow:0 6px 25px #001a2440}
      #detail{color:#c5f7df;margin:0 0 10px}
      nav{display:flex;gap:6px;flex-wrap:wrap}
      button{border:1px solid #77969e;background:#214b57;cursor:pointer;border-radius:7px;padding:6px 10px}
      button:disabled{opacity:.48;cursor:default}button:enabled:hover,button:focus-visible{outline:2px solid #fff}
      [data-label=ad]{background:#ffcfbd;color:#582815}[data-label=normal]{background:#c5f7df;color:#143744}
    </style><div id="shield"></div><div id="outline"></div>
    <section id="bar" role="dialog" aria-label="FW3 Guard 광고 표시">
    <button id="move" title="도구 위치 바꾸기" style="float:right;margin:0 0 8px 10px">위치 이동</button>
    <p id="detail" aria-live="polite">영역 클릭 · 휠로 범위 변경 · Esc 종료</p>
    <nav style="clear:both"><button id="parent" disabled>상위</button><button id="child" disabled>하위</button>
    <button data-label="ad" disabled>광고 확인</button><button data-label="normal" disabled>정상 콘텐츠</button>
    <button data-label="reset" disabled>판정 취소</button><button id="reveal">숨긴 항목 보기</button><button id="close">종료</button></nav></section>`;
    get("reveal").hidden=!hidden.size;
    document.documentElement.append(host);
    get("bar").style.left=Math.max(8,innerWidth-get("bar").offsetWidth-16)+"px";
    let frame=0;
    get("shield").addEventListener("pointermove",e=>{
      if (frame || selected || busy) return;
      frame=requestAnimationFrame(()=>{
        frame=0;
        if (!editing || selected) return;
        const el=choicesAt(e)[0];
        const rect=el?.getBoundingClientRect();
        Object.assign(get("outline").style,{left:(rect?.left||0)+"px",top:(rect?.top||0)+"px",
          width:(rect?.width||0)+"px",height:(rect?.height||0)+"px"});
      });
    });
    get("shield").addEventListener("pointerdown",point);
    get("shield").addEventListener("wheel",e=>{
      if (stack.length && !busy) {e.preventDefault();select(level+Math.sign(e.deltaY));}
    },{passive:false});
    get("bar").addEventListener("click",e=>{
      if(!e.isTrusted || busy) return;
      e.stopPropagation();
      if(e.target.id==="move") {
        const bar=get("bar");
        pinned=true;
        bar.style.top=(bar.getBoundingClientRect().top<innerHeight/2 ? Math.max(8,innerHeight-bar.offsetHeight-16) : 16)+"px";
      } else if(e.target.id==="close") close();
      else if(e.target.id==="reveal") {
        restore();
        e.target.hidden=true;
        text("숨긴 항목을 임시로 표시합니다. 종료하면 다시 적용됩니다.");
      }
      else if(e.target.id==="parent") select(level+1);
      else if(e.target.id==="child") select(level-1);
      else if(e.target.dataset.label) void mark(e.target.dataset.label);
    });
    window.addEventListener("keydown",key,true);
    window.addEventListener("resize",draw);
    window.addEventListener("scroll",draw,true);
    return true;
  }
  async function refresh(pick=false) {
    if (civitai && !pick) void updateSiteStyle();
    if (youtube && !pick) void updateShoppingStyle();
    const ticket=++running;
    const state=await send("state");
    if (ticket!==running) return {ok:false,error:"busy"};
    const next=JSON.stringify([state.version,state.total,state.pending,state.autoHide,location.href]);
    if (!pick && ready && state.ok && !editing && stamp===next) {
      if (queue.size && !scheduled && !scanning) {scheduled=true;requestIdleCallback(process,{timeout:500});}
      return true;
    }
    const initial=!stamp;
    stamp=next;
    ready=state.ok;
    auto=state.autoHide;
    stopScan();
    if (editing) {ready=false;close();ready=state.ok;}
    if ((!initial && !pick) || !ready) restore();
    if (pick) return ready ? {ok:open()} : {ok:false,error:state.error};
    startScan();
    return ready;
  }
  chrome.runtime.onMessage.addListener((msg,sender,reply)=>{
    if (sender.id!==chrome.runtime.id || !["pick","refresh"].includes(msg.action)) return;
    refresh(msg.action==="pick").then(reply,()=>reply({ok:false,error:"failed"}));
    return true;
  });
  document.addEventListener("visibilitychange",()=>{if(!document.hidden && !editing) void refresh();});
  window.addEventListener("pageshow",e=>{if(e.persisted) void refresh();});
  if (civitai && !document.body) {
    void updateSiteStyle();
    document.addEventListener("DOMContentLoaded",()=>{if (!document.hidden) void refresh();},{once:true});
  } else if (!document.hidden) void refresh();
})();
