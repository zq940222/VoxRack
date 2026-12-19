#pragma once
namespace voxrack {
constexpr auto phonePage = R"VRPHONE(<!doctype html>
<html lang="zh-CN">
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>VoxRack · 现场遥控</title>
<style>
*{box-sizing:border-box}
:root{color-scheme:dark;--ice:#7bd7ff;--rim:#2a405c;--amber:#ffb05c;--paper:#f3f7ff}
body{margin:auto;max-width:600px;background:#080e19;color:var(--paper);font:15px system-ui;padding:0 14px max(20px,env(safe-area-inset-bottom))}
header,section{display:flex;align-items:center;gap:8px}
header{justify-content:space-between;background:#080e19f7;padding:12px 0;position:sticky;top:0;z-index:1;border-bottom:1px solid var(--rim)}
header button{flex:none}header span{font-size:12px}header b{font-size:18px}header b:before{content:"";display:inline-block;width:4px;height:16px;background:var(--ice);box-shadow:5px -4px var(--amber),10px 2px var(--ice);border-radius:4px;margin:0 17px 0 2px}
small,span,p{color:#b4c5da}article{padding:14px;background:linear-gradient(#18263d,#111c2d);border:1px solid var(--rim);border-radius:16px;margin:12px 0}
button,select,input{min-width:0;min-height:46px;border:1px solid #354e6e;background:#20314a;color:inherit;border-radius:10px;padding:8px;font:inherit;flex:1;touch-action:manipulation}
button{font-weight:550}input,select{width:100%;font-size:16px;background:#070e1a}input[type=range]{accent-color:var(--ice);padding:0}
:focus-visible{outline:2px solid var(--ice);outline-offset:2px}
form button,.on{background:var(--ice);border-color:var(--ice);color:#070e1a}form button{padding:0 22px}
button:disabled,input:disabled,select:disabled{opacity:.47}button:active:enabled{filter:brightness(1.35);transform:translateY(1px)}
.danger,[data-a=record].on,[data-a^=mute].on{color:white;background:#a82b46;border-color:#e66076}
#pads{display:grid;grid-template-columns:repeat(4,1fr);gap:7px}section+section,#pads+section,select,article>small{margin-top:8px}
label{display:flex;align-items:center;gap:10px;font-size:14px}label+label{border-top:1px solid #21334a}
output{width:68px;color:var(--ice);text-align:right;font-variant-numeric:tabular-nums}
h3{margin:0 0 12px;font-size:17px}#songTitle{overflow-wrap:anywhere}#time{float:right;font:14px ui-monospace,monospace;color:var(--ice)}
#notice{color:var(--amber)}#notice:empty{display:none}#logout{width:100%;color:#b4c5da;background:none}
@media(max-width:380px){body{padding-inline:9px}header small{display:none}article{padding:10px}header{gap:4px}section{gap:5px}}
</style>
<header><b>VoxRack <small>现场遥控</small></b><span id="online">未连接</span><button data-a="panic" class="danger" hidden>紧急静音</button></header>
<article id="pair"><h3>连接演出电脑</h3><p>输入电脑「现场控制」页显示的配对码</p>
<form><section><input id="code" aria-label="配对码" type="password" autocomplete="off" autocapitalize="off" placeholder="配对码" required>
<button style="flex:none">连接</button></section></form></article>
<p id="notice" role="status"></p>
<main hidden>
<article><span id="time"></span><h3 id="songTitle"></h3>
<section><button data-a="prevSong">上一首</button><button data-a="play">播放</button><button data-a="nextSong">下一首</button></section>
<select id="song" aria-label="歌单"></select><select id="scene" aria-label="场景"></select></article>
<article id="macros"><h3>现场宏</h3></article>
<article id="levels"><h3>调音台</h3><section><button data-a="mute">人声静音</button><button data-a="muteMusic">伴奏静音</button></section></article>
<article><h3>人声效果</h3><section><button data-a="toggleVerb">混响</button><button data-a="toggleDelay">延迟</button><button data-a="toggleTune">修音</button></section></article>
<article><h3>音效板</h3><div id="pads"></div><section><button data-a="stopPads">停止音效</button></section></article>
<section><button data-a="record">录音</button></section>
<p><button id="logout">断开本机</button></p></main>
<script>
const el=id=>document.getElementById(id), main=document.querySelector('main')
let token='',inFlight=false,session=0
const levels={vocal:'人声音量',backing:'伴奏音量',reverb:'混响发送',delay:'延迟发送',fx:'效果返回',pads:'音效音量',tune:'修音强度',monitor:'监听总量',stream:'直播总量',macro1:'宏 1',macro2:'宏 2',macro3:'宏 3',macro4:'宏 4'}
const percent=k=>k==='tune'||k.startsWith('macro')
for(const [key,title] of Object.entries(levels)){
  const l=document.createElement('label'),s=document.createElement('input'),out=document.createElement('output')
  s.type='range';s.min=percent(key)?0:-60;s.max=percent(key)?100:['vocal','backing','fx','pads'].includes(key)?12:['stream','monitor'].includes(key)?6:0;s.step=0.5
  s.id='f'+key;out.id='v'+key;l.append(title,s,out);el(key.startsWith('macro')?'macros':'levels').append(l)
  s.oninput=()=>{s.dataset.hold=1;out.value=s.value+(percent(key)?'%':' dB')}
  s.onchange=()=>{send(key+'/'+s.value);delete s.dataset.hold}
  s.onpointercancel=()=>{delete s.dataset.hold}
}
for(let i=1;i<=8;i++){const b=document.createElement('button');b.textContent=i;b.dataset.a='pad'+i;el('pads').append(b)}
const buttons=[...document.querySelectorAll('[data-a]')],panic=document.querySelector('[data-a=panic]')
for(const b of buttons)b.onclick=()=>send(b.dataset.a)
for(const k of ['scene','song'])el(k).onchange=()=>{if(el(k).value)send(k+'/'+el(k).value)}
function disconnect(msg=''){session++;token='';main.hidden=panic.hidden=true;el('pair').hidden=false;el('online').textContent='未连接';el('notice').textContent=msg}
async function request(path,method){
 const res=await fetch(path,{method,cache:'no-store',headers:{Authorization:'Bearer '+token},signal:AbortSignal.timeout(3500)})
 if(res.status===403){disconnect('配对码无效或已重置');throw Error()}
 if(!res.ok)throw Error();return res.json()
}
async function send(a){
 try{await request('/action/'+a,'POST');poll()}
 catch{if(token)el('notice').textContent='操作未送达，请检查连接'}
}
async function poll(){
 if(!token||inFlight)return
 const mine=session;inFlight=true
 try{
  const s=await request('/state','GET');if(mine!==session||!s.levels)return
  el('pair').hidden=true;main.hidden=panic.hidden=false
  panic.textContent=s.panic?'已静音':'紧急静音'
  for(const control of document.querySelectorAll('main [data-a],main select'))control.disabled=s.panic
  el('online').textContent=s.lock?'已连接 · 演出锁定':'已连接'
  el('notice').textContent=s.panic?'输出已静音，请在电脑恢复':s.message
  el('songTitle').textContent=s.title||'未载入伴奏';el('time').textContent=s.time
  for(const k of ['scene','song']){
    const select=el(k),rows=s[k],sig=JSON.stringify(rows)
    if(select.dataset.sig!==sig){select.replaceChildren(new Option(k==='scene'?'切换场景':'选择歌曲',''));rows.forEach((name,i)=>select.add(new Option(name,String(i))));select.dataset.sig=sig}
    select.value=s[k+'Index']<0?'':String(s[k+'Index'])
  }
  for(const k in levels){
    const f=el('f'+k);if(!f.dataset.hold){f.value=s.levels[k];el('v'+k).value=Number(s.levels[k]).toFixed(1)+(percent(k)?'%':' dB')}
    f.disabled=s.panic||s.lock&&['monitor','stream'].includes(k)
  }
  for(const b of buttons){
    const a=b.dataset.a;b.classList.toggle('on',!!s[a]&&a!=='panic')
    if(['mute','muteMusic','toggleVerb','toggleDelay','toggleTune','record','play'].includes(a))b.setAttribute('aria-pressed',String(!!s[a]))
    if(a==='play')b.textContent=s.play?'暂停':'播放'
    if(a==='record'){b.textContent=s.record?'停止录音':'开始录音';b.disabled=s.panic||s.lock&&s.record}
  }
 }catch{if(token){el('online').textContent='离线';el('notice').textContent='等待电脑重新连接…'}}
 finally{inFlight=false}
}
document.querySelector('form').onsubmit=e=>{e.preventDefault();token=el('code').value.replace(/\s/g,'').toLowerCase();el('code').value='';session++;poll()}
el('logout').onclick=()=>disconnect()
setInterval(poll,600)
</script></html>)VRPHONE";
}
