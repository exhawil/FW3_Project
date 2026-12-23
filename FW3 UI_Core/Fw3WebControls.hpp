#pragma once
#include <string>

namespace fw3::ui {
// Shared controls for trusted local WebView pages. Install before the page script.
inline void install_web_controls(std::wstring& page) {
    const auto style=page.find(L"<style>");
    if(style==std::wstring::npos || page.find(L"<script>")==std::wstring::npos)return;
    page.insert(style,LR"FW3(<style>
*{box-sizing:border-box}
button,select{font:inherit;border:1px solid var(--line);color:inherit;background:var(--surface);border-radius:5px;min-height:32px;cursor:pointer}
button{padding:4px 10px}
button.primary{background:var(--accent);color:var(--on);border-color:transparent;min-width:78px;font-weight:600}
button:hover:not(:disabled),select:hover:not(:disabled){border-color:var(--accent)}
button:focus-visible,select:focus-visible,summary:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
button:disabled,select:disabled{cursor:default;opacity:.55}
select{padding:3px 6px;min-width:0;max-width:100%;text-overflow:ellipsis}
.glyph{width:var(--icon,16px);height:var(--icon,16px);flex:none;fill:none;stroke:currentColor;stroke-width:16;stroke-linejoin:round;stroke-linecap:round}
[data-icon]{display:inline-flex;align-items:center;justify-content:center;gap:8px}
summary{cursor:pointer;font-weight:600}
.switch{position:relative;padding:0;min-height:20px;height:20px;width:38px;border-radius:12px;background:var(--canvas);border-color:var(--muted)}
.switch:before{content:"";position:absolute;top:3px;left:4px;width:12px;height:12px;border-radius:50%;background:var(--muted)}
.switch[aria-checked=true]{background:var(--accent);border-color:var(--accent)}
.switch[aria-checked=true]:before{left:20px;background:var(--on)}
progress{display:block;width:100%;height:7px;appearance:none;margin:8px 0}
progress::-webkit-progress-bar{background:var(--line);border-radius:6px}
progress::-webkit-progress-value{background:var(--accent);border-radius:6px}
[hidden]{display:none!important}
.wbRow{display:flex;align-items:center;flex-wrap:wrap;gap:7px;padding:5px 0}
.wbRow>:first-child{min-width:0;overflow-wrap:anywhere;flex:auto}
.wbRow input[type=number]{width:6em}
.wbRow select,.wbRow input{max-width:100%;width:auto}
.actionSet{display:flex;flex:none}
.actionSet button{border-radius:5px 0 0 5px;border-right:0}
.actionSet select{border-radius:0 5px 5px 0;min-width:0;font-size:inherit}
.actionSet select option{text-indent:0}
.actionSet select{width:31px;padding:0;cursor:pointer;color:transparent;text-indent:0}
.actionSet select option{color:var(--text);background:var(--surface)}
.fwVertical{position:relative;touch-action:none;user-select:none;cursor:col-resize;background:linear-gradient(to right,var(--canvas) 50%,var(--surface) 50%)}
.fwVertical::before,.fwVertical::after{content:"";position:absolute;inset:0 4px;background:var(--line)}
.fwVertical::after{inset:calc(50% - 22px) 3px;border-radius:2px}
.fwVertical:is(:hover,:focus-visible,.dragging)::before{inset:0 3px;background:var(--accent)}
.fwVertical:is(:hover,:focus-visible,.dragging)::after{background:var(--accent)}
.fwHorizontal::before{content:"";height:3px;width:48px;background:var(--line);border-radius:4px}
.fwHorizontal:is(:hover,:focus-visible,.dragging)::before{background:var(--accent)}
.fwHorizontal:focus-visible{outline:1px solid var(--accent)}
.fwChoices{overflow:auto;overscroll-behavior:contain;overflow-anchor:none;flex:1;min-height:0}
.fwChoices>div{position:relative}
.fwChoices [role=option]{box-sizing:border-box;position:absolute;left:0;right:0;align-items:center}
.fwChoices [role=option]{cursor:pointer;display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:12px;padding:6px 10px}
.fwChoices span{overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
.fwChoices span+span{color:var(--muted)}
.fwChoices [aria-selected=true]{background:var(--accent);color:var(--on)}
.fwChoices [aria-selected=true] span{color:inherit}
body{color-scheme:var(--scheme,normal);margin:0;background:var(--canvas);color:var(--text);font:var(--body,14px)/1.45 "Segoe UI","Malgun Gothic",sans-serif}
input:not([type=checkbox],[type=radio]),textarea{font:inherit;color:inherit;background:var(--surface);border:1px solid var(--line);padding:5px 8px;border-radius:5px;min-width:0}
input:focus,textarea:focus{outline:1px solid var(--accent)}
:where(dialog,aside,.tools) :is(button:not(.switch),select,input:not([type=checkbox],[type=radio])){height:max(32px,2.25em)}
dialog{color:var(--text);background:var(--surface);border:1px solid var(--line);border-radius:10px;padding:16px}
dialog::backdrop{background:#14263b55}
dialog [aria-pressed=true]{background:var(--accent);color:var(--on)}
.fwPanel{width:min(900px,96vw);inset:5vh 0 auto;margin:0 auto;overflow:hidden;max-height:90dvh}
.fwPanel .fwTabHeader{align-items:flex-start;flex-wrap:nowrap;padding:0 0 5px;border-bottom:1px solid var(--line)}
.fwPanel .fwTabHeader .fwClose{width:var(--tab-face);height:var(--tab-face);min-height:0;padding:0;border-radius:6px;flex:none}
.fwPanel[open]{display:flex;flex-direction:column}
.fwPopup{position:fixed;margin:0;padding:12px;max-height:92vh;overflow:auto;border-radius:8px;box-shadow:0 6px 28px #0003}
.fwPopup::backdrop{background:transparent}
.fwHorizontal{display:flex;flex:none;height:18px;align-items:center;justify-content:center;cursor:row-resize;touch-action:none;user-select:none}

</style>)FW3");
    page.insert(page.find(L"<script>"), LR"FW3(<style>
.fwTableFrame{display:flex;min-height:0;overflow-x:auto;overflow-y:hidden;border:1px solid var(--line);border-radius:6px;overscroll-behavior:contain}
.fwTable{border-spacing:0;display:flex;flex-direction:column;min-height:0;width:100%;min-width:var(--table-min,0px);line-height:1.35;font-variant-numeric:tabular-nums}
.fwTable :is(th,td){text-align:center;padding:var(--cell-padding,5px 6px);overflow-wrap:anywhere}
.fwTable thead{flex:none;overflow:hidden;background:color-mix(in srgb,var(--accent) 15%,var(--surface));scrollbar-gutter:stable}
.fwTable tbody{display:block;overflow-y:auto;overflow-x:hidden;scrollbar-gutter:stable;overscroll-behavior:contain;min-height:0}
.fwTable tr{display:grid;grid-template-columns:var(--columns);align-items:center}
.fwTable :is(th,td){min-width:0}
.fwTable tbody tr+tr{border-top:1px solid color-mix(in srgb,var(--line) 50%,var(--surface))}
.fwTable thead th{background:transparent} .fwTable tbody td:only-child{grid-column:1/-1}
.fwTable th[aria-sort]{box-shadow:inset 0 -2px var(--accent)}
.fwTable th{white-space:nowrap;background:color-mix(in srgb,var(--accent) 15%,var(--surface));color:var(--accent);border-bottom:1px solid var(--accent)}
.fwTable th button{font:inherit;color:inherit;border:none;background:none;padding:0;min-height:0;height:auto}
.fwTable th button:hover{text-decoration:underline}
.fwTable th[aria-sort=ascending] button::after{content:' ↑'}
.fwTable th[aria-sort=descending] button::after{content:' ↓'}
.fwTable tbody tr:hover{background:color-mix(in srgb,var(--accent) 5%,var(--surface))}
@media(forced-colors:active){.fwTable th{background:Canvas;color:CanvasText}}
.fwTable th button{white-space:nowrap;max-width:100%}
/* Every single-choice field reserves the same area for its indicator. */
@media(forced-colors:none){
 select:not([multiple]):not([size]){
  appearance:none;padding-right:29px!important;
  background-image:var(--select-chevron);
  background-size:12px 8px;background-position:right 9px center;background-repeat:no-repeat;
 }
}

</style>
<script>
const fwControls={
 icon(el,name,paths,iconSize){
 el.dataset.icon=name;
 if(!paths.has(name))return;
 const ns='http://www.w3.org/2000/svg';
 let svg=el.querySelector(':scope > svg.glyph');
 if(!svg){
  svg=document.createElementNS(ns,'svg');svg.setAttribute('class','glyph');svg.setAttribute('aria-hidden','true');
  svg.setAttribute('viewBox','0 0 '+iconSize+' '+iconSize);
  svg.append(document.createElementNS(ns,'path'));el.prepend(svg);
 }
 svg.firstChild.setAttribute('d',paths.get(name));
},
 actionSet(label,items,btn,act){
 const box=document.createElement('div'),menu=document.createElement('select');
 box.className='actionSet';menu.ariaLabel=label;menu.title=label;
 const empty=new Option('');empty.hidden=true;menu.add(empty);
 for(const [text] of items)menu.add(new Option(text));
 menu.onchange=()=>{if(!menu.selectedIndex)return;const run=items[menu.selectedIndex-1][1];menu.selectedIndex=0;act(run)()};
 box.append(btn(...items[0]),menu);return box;
},
 splitter(el,start,save){
  let move;
  el.onpointerdown=e=>{
   if(e.button!==0||move)return;
   e.preventDefault();move=start();
   const x=e.clientX,y=e.clientY;
   el.onpointermove=p=>{if(el.hasPointerCapture(p.pointerId))move(p.clientX-x,p.clientY-y)};
   el.setPointerCapture(e.pointerId);el.classList.add('dragging');
  };
  el.onlostpointercapture=()=>{move=el.onpointermove=null;el.classList.remove('dragging');save()};
 },

 theme(){
  const ink=getComputedStyle(document.body).color;
  const chevron='<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 12 8"><path d="M1 1.5 6 6.5 11 1.5" fill="none" stroke="'+ink+'" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"/></svg>';
  document.body.style.setProperty('--select-chevron','url("data:image/svg+xml,'+encodeURIComponent(chevron)+'")');

 },
 sort(table,changed,initial=''){
  let key='',direction=1;
  const heads=table.tHead.querySelectorAll('th[data-key]');
  function select(next){
   const head=Array.from(heads).find(h=>h.dataset.key===next);
   direction=key===next?-direction:head?.hasAttribute('data-desc')?-1:1;
   key=next;
   for(const h of heads)h.removeAttribute('aria-sort');
   head?.setAttribute('aria-sort',direction===1?'ascending':'descending');
   table.tBodies[0].scrollTop=0;
  }
  for(const h of heads){
   const button=document.createElement('button');button.type='button';
   button.append(...h.childNodes);h.append(button);
   button.onclick=()=>{select(h.dataset.key);changed()};
  }
  select(initial);
  return {
   get key(){return key},
   reset(){key='';select(initial)},
   apply(list){
    if(!key)return list;
    return list.sort((a,b)=>{
     const x=a[key],y=b[key];
     if(x==null||y==null)return Number(x==null)-Number(y==null);
     return direction*(typeof x==='string'?x.localeCompare(y,'ko'):x-y);
    });
   }
  };
 }
};
</script>
)FW3");
}
} // namespace fw3::ui
