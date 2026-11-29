/*
 * 页面：基础（门户） / 欢迎 / 关于 / 高级 / 诊断 / 已保存
 *
 * 视觉：默认浅色，可手动切深色（选择记在 localStorage）；无 logo，
 *      靠"标题前一个空心圆点"表达连接状态（绿色=已连接，红色=断开）。
 *      所有用户数据在 JS 里都要过 esc()/textContent，避免 SSID 之类的内容被当成 HTML。
 */

#include "web_ui.h"

const char XDF_CSS[] = R"HTML(
/* 浅色（默认） */
:root{--radius:14px;--radius-sm:10px;
--bg:#f6f8fa;--glow:rgba(9,105,218,.06);
--panel:#ffffff;--panel2:#ffffff;--border:#d8dee4;
--fg:#1f2328;--muted:#59636e;
--accent:#0969da;--ok:#1a7f37;--err:#cf222e;--btn:#1f883d;
--btn-bg:#f6f8fa;--btn-hover:#eef1f4;--btn-bh:#c3ccd6;
--grid-bg:#ffffff;--grid-hover:#f6f8fa;
--pre-bg:#f6f8fa;--pre-fg:#1f2328;--hd-bg:rgba(0,0,0,.02);
--ph:#656d76;--modal:rgba(0,0,0,.45);--tabs:#eef1f4;--warn:#9a6700}
/* 深色：由 <html data-theme="dark"> 打开 */
html[data-theme="dark"]{--bg:#0b0e14;--glow:rgba(88,166,255,.10);
--panel:#141a24;--panel2:#0f141c;--border:#232c3a;
--fg:#e6edf7;--muted:#8b98ad;
--accent:#58a6ff;--ok:#3fb950;--err:#f85149;--btn:#238636;
--btn-bg:#1b2330;--btn-hover:#243044;--btn-bh:#334155;
--grid-bg:#141a24;--grid-hover:#182031;
--pre-bg:#0a0e15;--pre-fg:#c9d1d9;--hd-bg:rgba(255,255,255,.02);
--ph:#7d8da3;--modal:rgba(0,0,0,.62);--tabs:#0f141c;--warn:#d29922}
*{box-sizing:border-box}
html,body{margin:0;padding:0}
body{min-height:100vh;padding:0 0 40px;color:var(--fg);
background:radial-gradient(900px 480px at 50% -8%,var(--glow),transparent 65%),var(--bg);
font:14px/1.6 -apple-system,BlinkMacSystemFont,"Segoe UI","Noto Sans SC",sans-serif;
-webkit-text-size-adjust:100%}
.wrap{max-width:620px;margin:0 auto;padding:0 18px}
header{display:flex;align-items:center;gap:8px;padding:16px 0}
header h1{font-size:15px;font-weight:600;margin:0}
.spacer{flex:1}
.badge{font:12px/1 ui-monospace,SFMono-Regular,Consolas,monospace;color:var(--muted);
border:1px solid var(--border);border-radius:999px;padding:4px 9px;white-space:nowrap}
.badge.ok{color:var(--ok);border-color:currentColor}
.badge.off{color:var(--err);border-color:currentColor}
.hero{text-align:center;padding:40px 0 24px}
.brand{font-size:30px;font-weight:700;letter-spacing:-.025em;line-height:1.2;margin:0 0 8px;
display:flex;align-items:center;justify-content:center;gap:12px}
.tag{color:var(--muted);font-size:13.5px;margin:0}
.status{width:13px;height:13px;border-radius:50%;border:2px solid var(--ok);flex:none;
box-shadow:0 0 0 4px rgba(63,185,80,.10);transition:border-color .2s,box-shadow .2s}
.status.off{border-color:var(--err);box-shadow:0 0 0 4px rgba(248,81,73,.10)}
.alert{display:flex;align-items:center;justify-content:space-between;gap:12px;
padding:12px 16px;margin:0 0 14px;border:1px solid rgba(248,81,73,.35);
background:rgba(248,81,73,.08);border-radius:var(--radius);font-size:13.5px}
.tabs{display:flex;gap:6px;margin:0 0 14px;padding:4px;background:var(--tabs);
border:1px solid var(--border);border-radius:var(--radius-sm)}
.tab{flex:1;padding:9px 12px;background:transparent;border:0;color:var(--muted);font-weight:600}
.tab:hover{background:var(--btn-hover);border-color:transparent}
.tab.on{background:var(--panel);color:var(--fg);box-shadow:inset 0 0 0 1px var(--border),0 1px 2px rgba(0,0,0,.08)}
.search{display:flex;gap:10px;margin:0 0 16px}
.search input{flex:1 1 auto}
input,select{width:100%;min-width:0;padding:12px 14px;border:1px solid var(--border);border-radius:var(--radius-sm);
background:var(--panel2);color:var(--fg);font:inherit;font-size:16px;
transition:border-color .15s,box-shadow .15s}
input:focus,select:focus{outline:none;border-color:var(--accent);box-shadow:0 0 0 3px rgba(88,166,255,.18)}
input::placeholder{color:var(--ph)}
button{flex:none;font:inherit;font-weight:600;font-size:14px;padding:11px 18px;border-radius:var(--radius-sm);
border:1px solid var(--border);background:var(--btn-bg);color:var(--fg);cursor:pointer;white-space:nowrap;
transition:background .15s,border-color .15s,transform .06s}
button:hover{background:var(--btn-hover);border-color:var(--btn-bh)}
button:active{transform:translateY(1px)}
button.pri{background:var(--btn);border-color:#2ea043;color:#fff}
button.pri:hover{background:#2ea043}
button.danger{color:var(--err)}
button:disabled{opacity:.5;cursor:default}
a{color:var(--accent);text-decoration:none}
a:hover{text-decoration:underline}
.panel{background:var(--panel);border:1px solid var(--border);border-radius:var(--radius);
margin-bottom:14px;overflow:hidden}
.panel>.hd{padding:11px 16px;border-bottom:1px solid var(--border);font-weight:600;font-size:11.5px;
color:var(--muted);text-transform:uppercase;letter-spacing:.08em;background:var(--hd-bg)}
.panel>.bd{padding:16px}
.row{display:flex;gap:10px;align-items:center}
.center{text-align:center}
.kv{display:grid;grid-template-columns:88px minmax(0,1fr);gap:8px 14px;font-size:13.5px}
.kv .k{color:var(--muted)}
.mono{font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12.5px}
.muted{color:var(--muted)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;margin-bottom:14px}
.grid a{display:flex;align-items:center;justify-content:center;padding:15px 8px;text-align:center;
border:1px solid var(--border);border-radius:var(--radius-sm);color:var(--fg);background:var(--grid-bg);
font-weight:500;transition:border-color .15s}
.grid a:hover{border-color:var(--accent);background:var(--grid-hover);text-decoration:none}
.item{display:flex;justify-content:space-between;gap:10px;padding:10px 16px;
border-bottom:1px solid var(--border);cursor:pointer;font-size:13.5px;min-width:0}
.item>*{min-width:0}
.item:last-child{border-bottom:0}
.item:hover{background:var(--grid-hover)}
/* 快捷入口行：窄屏时名称/链接各占一行，避免输入框被挤到看不出内容 */
.sc-item{flex-wrap:wrap}
.sc-row{display:flex;gap:8px;margin-bottom:8px;flex-wrap:wrap;align-items:center}
.sc-row input{width:auto;min-width:0}
.sc-name{flex:0 1 30%}
.sc-url{flex:1 1 55%}
@media (max-width:420px){
.sc-item>span:last-child{flex-basis:100%;text-align:left;font-size:12px}
.sc-row .sc-name{flex:1 1 100%}
.sc-row .sc-url{flex:1 1 70%}
}
pre{background:var(--pre-bg);border:1px solid var(--border);border-radius:var(--radius-sm);padding:12px;margin:0;
white-space:pre-wrap;word-break:break-all;font:12px/1.6 ui-monospace,SFMono-Regular,Consolas,monospace;color:var(--pre-fg)}
.note{color:var(--muted);font-size:12.5px;margin:10px 0 0}
ul.feat{margin:10px 0 16px;padding-left:20px;color:var(--muted);font-size:13px}
ul.feat li{margin:6px 0}
.step{color:var(--muted);font-size:11.5px;letter-spacing:.08em;text-transform:uppercase;margin:0 0 10px}
.sec{color:var(--muted);font-size:11.5px;letter-spacing:.08em;text-transform:uppercase;margin:0 0 8px 2px}
.author{display:flex;align-items:center;gap:12px}
.avatar{width:48px;height:48px;border-radius:50%;flex:none;display:block;object-fit:cover;
border:1px solid var(--border);background:#fff}
.aname{font-weight:600;font-size:15px;margin-bottom:2px}
.modal{position:fixed;inset:0;z-index:50;display:flex;align-items:center;justify-content:center;
padding:20px;background:var(--modal)}
.modal-card{width:100%;max-width:340px;padding:18px;background:var(--panel);
border:1px solid var(--border);border-radius:var(--radius)}
.m-title{font-weight:600;font-size:14px;margin:0 0 12px}
.mailbox{padding:12px;text-align:center;border:1px solid var(--border);border-radius:var(--radius-sm);
background:var(--panel2);font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:14px;
user-select:all;-webkit-user-select:all}
/* 右下角主题切换 */
.themebtn{position:fixed;right:16px;bottom:16px;z-index:40;width:42px;height:42px;padding:0;
border-radius:50%;border:1px solid var(--border);background:var(--panel);color:var(--fg);
font-size:17px;line-height:1;display:flex;align-items:center;justify-content:center;
box-shadow:0 2px 8px rgba(0,0,0,.18)}
footer{margin-top:20px;font-size:12.5px;display:flex;gap:18px;justify-content:center;flex-wrap:wrap}
footer a{color:var(--muted)}
footer a:hover{color:var(--accent);text-decoration:none}
/* 可访问性与移动端收尾 */
:root{color-scheme:light}
html[data-theme="dark"]{color-scheme:dark}
body{padding-bottom:calc(72px + env(safe-area-inset-bottom))}
.themebtn{bottom:calc(16px + env(safe-area-inset-bottom))}
.kv span,.grid a,.item span,.mono{overflow-wrap:anywhere}
.alert{flex-wrap:wrap}
.modal-card{max-height:calc(100vh - 40px);overflow:auto}
.grid a{min-height:48px}
.search button{min-width:72px}
button{touch-action:manipulation}
.sr-only{position:absolute;width:1px;height:1px;padding:0;margin:-1px;overflow:hidden;
clip:rect(0 0 0 0);white-space:nowrap;border:0}
:focus-visible,button:focus-visible,a:focus-visible,input:focus-visible,select:focus-visible{
outline:2px solid var(--accent);outline-offset:2px}
@media (prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
)HTML";

/* ---------------- 主题脚本 ---------------- */

const char THEME_JS[] = R"JS(/* 主题：默认浅色，选择记在 localStorage */
(function(){
  var t='light';
  try{ if(localStorage.getItem('theme')==='dark') t='dark'; }catch(e){}
  document.documentElement.setAttribute('data-theme',t);
  document.documentElement.style.colorScheme=t;
})();
function themeNow(){
  return document.documentElement.getAttribute('data-theme')==='dark'?'dark':'light';
}
function applyThemeMeta(){
  var m=document.querySelector('meta[name="theme-color"]');
  if(m) m.setAttribute('content',themeNow()==='dark'?'#0b0e14':'#f6f8fa');
}
function syncThemeBtn(){
  var b=document.getElementById('themeBtn');
  if(!b) return;
  var dark=themeNow()==='dark';
  b.textContent=dark?'☀':'☾';
  var tip=dark?'切换到浅色模式':'切换到深色模式';
  b.title=tip;
  b.setAttribute('aria-label',tip);
  b.setAttribute('aria-pressed',dark?'true':'false');
  applyThemeMeta();
}
function setTheme(t){
  var dark=t==='dark';
  document.documentElement.setAttribute('data-theme',dark?'dark':'light');
  document.documentElement.style.colorScheme=dark?'dark':'light';
  try{ localStorage.setItem('theme',dark?'dark':'light'); }catch(e){}
  syncThemeBtn();
  if(window.__onThemeChange) window.__onThemeChange(dark?'dark':'light');
}
function toggleTheme(){
  setTheme(themeNow()==='dark'?'light':'dark');
}
document.addEventListener('DOMContentLoaded',function(){
  syncThemeBtn();
  if(window.__onThemeChange) window.__onThemeChange(themeNow());
});
)JS";

/* ---------------- 基础：门户 ---------------- */

const char PAGE_PORTAL[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="theme-color" content="#f6f8fa">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap" role="main">
<div class="hero">
  <h1 class="brand"><span class="status off" id="st"></span>XDF Web</h1>
  <p class="tag">把你的设备接到任意网页</p>
</div>

<form class="search" onsubmit="return go(event)">
  <input id="u" type="text" aria-label="网址或搜索词" placeholder="输入网址或搜索词"
    autocapitalize="off" autocorrect="off" autocomplete="off" spellcheck="false" inputmode="url">
  <button class="pri" type="submit">打开</button>
</form>

<div class="alert" id="offline" role="alert" style="display:none">
  <span>未连上上游 WiFi</span>
  <button class="pri" type="button" onclick="location.href='/settings'">去连接</button>
</div>

<div id="scFixedWrap">
  <p class="sec">常用</p>
  <div class="grid" id="scFixed"></div>
</div>

<p class="note" id="scHint" style="display:none">还没有自己的快捷入口，可在「设置 → 快捷访问」里添加。</p>

<div id="scCustomWrap" style="display:none">
  <p class="sec">我的</p>
  <div class="grid" id="scCustom"></div>
</div>

<div class="panel"><div class="hd">状态</div>
  <div class="bd kv" id="kv" role="status" aria-live="polite"><span class="k">读取中</span><span></span></div>
</div>

<footer><a href="/about">关于</a><a href="/diag">诊断</a><a href="/settings">设置</a></footer>
</div>
<script>
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
/* 默认搜索引擎：想换直接改这一行（DuckDuckGo: https://duckduckgo.com/?q=） */
var SEARCH='https://cn.bing.com/search?q=';
function go(e){
  e.preventDefault();
  var v=$('u').value.trim();
  if(!v)return false;
  if(/^[a-z][a-z0-9+.-]*:\/\//i.test(v)){
    // 只允许 http(s)，挡住 javascript:/data:/vbscript: 这类伪协议
    if(!/^https?:\/\//i.test(v))v=SEARCH+encodeURIComponent(v);
  }else if(/^[\w-]+(\.[\w-]+)+([\/:?#]|$)/.test(v)){
    v='https://'+v;
  }else{
    v=SEARCH+encodeURIComponent(v);
  }
  location.href=v;
  return false;
}
function fillGrid(box, raw){
  box.innerHTML='';
  (raw||'').split('\n').forEach(function(line){
    var p=line.split('\t');
    if(p.length<2||!p[0])return;
    if(!/^https?:\/\//i.test(p[1]))return;   // 只允许 http(s)，防止 javascript: 注入
    var a=document.createElement('a');
    a.href=p[1];a.textContent=p[0];
    box.appendChild(a);
  });
  return box.children.length;
}
function loadSc(){
  fetch('/api/shortcuts',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    var nf=fillGrid($('scFixed'),j.fixed);
    var nc=fillGrid($('scCustom'),j.custom);
    $('scFixedWrap').style.display=nf?'':'none';
    $('scCustomWrap').style.display=nc?'':'none';
    $('scHint').style.display=(nf&&!nc)?'':'none';
  }).catch(function(){});
}
function tick(){
  fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    $('st').className='status'+(j.sta?'':' off');
    $('offline').style.display=j.sta?'none':'flex';
    $('kv').innerHTML=
      '<span class="k">上游</span><span>'+esc(j.ssid||'未设置')+(j.sta?'':'（离线）')+'</span>'+
      '<span class="k">网关</span><span class="mono">'+esc(j.ap_ip)+'</span>'+
      '<span class="k">信号</span><span>'+(j.sta?esc(j.rssi)+' dBm':'—')+'</span>'+
      '<span class="k">设备</span><span>'+esc(j.clients)+' 台在线</span>'+
      '<span class="k">运行</span><span>'+esc(j.uptime_min)+' 分钟</span>';
  }).catch(function(){});
}
loadSc();tick();setInterval(tick,10000);
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 首次使用：欢迎 / 引导连上游 ---------------- */

const char PAGE_WELCOME[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="theme-color" content="#f6f8fa">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>欢迎 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap" role="main">
<div class="hero">
  <h1 class="brand">XDF Web</h1>
  <p class="tag">ESP32 强制门户网关</p>
</div>

<div class="panel" id="intro"><div class="bd">
  <p style="margin:0 0 10px">欢迎使用 XDF Web，此设备专为 XDF 设计，但理论上任何没有禁用强制门户的学习机都可以使用，可以让你的学习机访问任何网站。
  接下来需要几步设置。祝您使用愉快！</p>
  <ul class="feat">
    <li>两步完成：选 WiFi、输密码</li>
    <li>不用改设备：不装 App、不改系统设置</li>
    <li>连上后可以直接打开常用网站</li>
  </ul>
  <div class="center"><button class="pri" type="button" onclick="startSetup()">开始配置</button></div>
</div></div>

<div class="panel" id="form" style="display:none"><div class="hd">连接上游 WiFi</div><div class="bd">
  <p class="step">XDF Web 将使用这个 WiFi 连接互联网。仅支持 2.4GHz</p>
  <div class="row" style="margin-bottom:8px">
    <input id="ssid" aria-label="上游 SSID" placeholder="WiFi 名称"
      autocapitalize="off" autocorrect="off" autocomplete="off" spellcheck="false">
    <button id="scanBtn" type="button" onclick="scan()">扫描</button>
  </div>
  <div class="row" style="margin-bottom:10px">
    <input id="pass" type="password" aria-label="上游密码" placeholder="密码" autocomplete="off">
  </div>
  <div class="row">
    <button class="pri" id="go" type="button" onclick="join()">保存并连接</button>
    <span class="muted mono" id="st" role="status" aria-live="polite"></span>
  </div>
  <div id="list" style="margin-top:10px"></div>
  <p class="note" id="msg" role="alert" aria-live="polite"></p>
</div></div>

<div class="panel" id="done" style="display:none"><div class="bd">
  <p style="margin:0 0 20px;font-size:20px;text-align:center">连接成功</p>
  <p style="margin:0 0 10px">已连接上游 WiFi，可以上网了。</p>
  <div class="center"><button class="pri" onclick="location.href='/'">开始浏览</button></div>
</div></div>

<footer><a href="/about">关于</a><a href="/settings">设置</a></footer>
</div>
<script>
var TOKEN='';
var tokenP=fetch('/api/token',{cache:'no-store'}).then(function(r){return r.json()})
  .then(function(j){TOKEN=(j&&j.t)||'';})
  .catch(function(){TOKEN='';});
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
function post(u,d){
  return tokenP.then(function(){
    if(!TOKEN) throw new Error('no-token');
    d.t=TOKEN;
    return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(r){return r.json()});
  });
}
var scanning=false;
function scanDone(){
  scanning=false;
  var b=$('scanBtn');
  if(b)b.disabled=false;
}
function scan(){
  if(scanning)return;
  scanning=true;
  var b=$('scanBtn');
  if(b)b.disabled=true;
  var box=$('list');
  box.innerHTML='<div class="item muted">扫描中…约 3-5 秒，期间热点可能短暂中断</div>';
  post('/api/scan',{}).then(function(j){
    if(!j||!j.ok){
      scanDone();
      box.innerHTML='<div class="item muted">'+esc(j&&j.err?j.err:'扫描启动失败')+'，请再点一次「扫描」</div>';
      return;
    }
    pollScan(box,0);
  }).catch(function(){scanDone();box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
function pollScan(box,tries){
  fetch('/api/scan/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(j.state==='running'&&tries<40){setTimeout(function(){pollScan(box,tries+1)},400);return;}
    scanDone();
    box.innerHTML='';
    if(j.state==='running'){box.innerHTML='<div class="item muted">扫描超时，请再点一次「扫描」</div>';return;}
    if(j.state==='failed'){box.innerHTML='<div class="item muted">扫描失败，请再点一次「扫描」</div>';return;}
    if(!j.nets||!j.nets.length){box.innerHTML='<div class="item muted">附近没扫到 2.4G 信号，也可以直接手动输入名称</div>';return;}
    j.nets.forEach(function(n){
      var d=document.createElement('div');d.className='item';d.tabIndex=0;d.setAttribute('role','button');
      var s=document.createElement('span');s.textContent=n.ssid||'(未命名)';
      var r=document.createElement('span');r.className='muted mono';
      r.textContent=n.rssi+' dBm'+(n.enc?' 加密':' 开放');
      d.appendChild(s);d.appendChild(r);
      var pick=function(){$('ssid').value=n.ssid;};
      d.onclick=pick;
      d.onkeydown=function(e){if(e.key==='Enter'||e.key===' '){e.preventDefault();pick();}};
      box.appendChild(d);
    });
  }).catch(function(){scanDone();box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
function join(){
  var ssid=$('ssid').value.trim();
  if(!ssid){$('msg').textContent='先选一个 WiFi';return;}
  $('go').disabled=true;
  $('st').textContent='连接中…';
  $('msg').textContent='最多等 20 秒';
  post('/api/upstream',{ssid:ssid,pass:$('pass').value}).then(function(j){
    if(!j||!j.ok){fail(j&&j.err?j.err:'参数不合法');return;}
    poll(0);
  }).catch(function(){fail('请求失败或令牌失效，请刷新页面');});
}
function fail(m){
  $('go').disabled=false;
  $('st').textContent='';
  $('msg').textContent='未能连接：'+m+'。检查密码，或换一个 2.4G 信号重试。';
}
function startSetup(){
  $('intro').style.display='none';
  $('form').style.display='';
  var s=$('ssid');
  if(s)s.focus();
}
function ok(){
  $('form').style.display='none';
  $('done').style.display='';
  var b=$('done').querySelector('button');
  if(b)b.focus();
}
function poll(n){
  fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(j.sta){ok();return;}
    if(n<40){setTimeout(function(){poll(n+1)},500);return;}
    fail('连接超时');
  }).catch(function(){
    if(n<60){setTimeout(function(){poll(n+1)},500);return;}
    fail('设备没有响应');
  });
}
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 关于 ---------------- */

const char PAGE_ABOUT[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="theme-color" content="#f6f8fa">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>关于 · XDF Web</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap" role="main">
<div class="hero">
  <h1 class="brand">XDF Web</h1>
  <p class="tag">ESP32 强制门户网关</p>
  <p class="muted mono" id="ver" role="status" style="margin-top:6px"></p>
</div>

<div class="panel"><div class="hd">这是什么</div><div class="bd">
  <p style="margin:0 0 10px">XDF Web，此设备专为 XDF 设计，但理论上任何没有禁用强制门户的学习机都可以使用，可以让你的学习机访问任何网站。
  学习机连上该设备 WiFi 后，系统会自动弹出
  “登录网络”的页面 —— 那就是入口；通过它，受限设备也能像接普通 WiFi 一样上网。</p>
  <p class="note">流量经本机转发到上游 WiFi。固件不解密、不修改网页内容，
  所以证书校验和视频都能正常工作。</p>
</div></div>

<div class="panel"><div class="hd">它是怎么做的</div><div class="bd kv">
  <span class="k">门户</span><span>劫持系统探针域名，返回 302 而不是 204</span>
  <span class="k">转发</span><span>APSTA + NAPT，HTTPS 原样透传</span>
  <span class="k">DNS</span><span>只劫持探针域名，其余转发上游并缓存</span>
  <span class="k">适配</span><span>新设备接入先全劫持，拿到探针域名后自动记住</span>
</div></div>

<div class="panel"><div class="hd">已知限制</div><div class="bd"><ul class="feat">
  <li>只支持 2.4GHz 上游，5GHz 连不上</li>
  <li>单射频收一次发一次，同一时间只适合一台设备看视频</li>
  <li>设备本身没有 DRM 模块时，会员高清内容仍然放不了</li>
  <li>依赖设备系统会弹门户；ROM 关掉这项功能就没法用</li>
</ul></div></div>

<div class="panel"><div class="hd">关于作者</div><div class="bd">
  <div class="author">
    <img class="avatar" src="/logo.png" alt="Sourcex" width="48" height="48">
    <div>
      <div class="aname">Sourcex</div>
      <div class="muted mono">sourcexex@outlook.com</div>
    </div>
  </div>
  <div class="row" style="margin-top:14px;gap:18px">
    <a href="#" onclick="showMail();return false">邮件</a>
    <a href="https://github.com/sourcexex/" rel="noopener noreferrer">GitHub</a>
  </div>
</div></div>

<footer><a href="/">返回门户</a><a href="/diag">诊断</a><a href="/settings">设置</a></footer>
</div>

<div class="modal" id="mailModal" role="dialog" aria-modal="true" aria-labelledby="mailTitle"
     aria-hidden="true" style="display:none" onclick="if(event.target===this)closeMail()">
  <div class="modal-card">
    <p class="m-title" id="mailTitle">联系作者</p>
    <p class="muted" style="margin:0 0 12px;font-size:12.5px">复制下面的地址，用任意邮箱应用发送即可。</p>
    <div class="mailbox" id="mailAddr">sourcexex@outlook.com</div>
    <div class="row" style="margin-top:14px">
      <button class="pri" id="copyBtn" type="button" onclick="copyMail()">复制地址</button>
      <button type="button" onclick="closeMail()">关闭</button>
    </div>
    <p class="note" id="mailMsg" role="status" aria-live="polite"></p>
  </div>
</div>

<script>
var mailLastFocus=null;
function mailModal(){return document.getElementById('mailModal');}
function showMail(){
  var m=mailModal();
  if(!m)return;
  mailLastFocus=document.activeElement;
  document.getElementById('mailMsg').textContent='';
  m.style.display='flex';
  m.setAttribute('aria-hidden','false');
  var b=document.getElementById('copyBtn');
  if(b)b.focus();
}
function closeMail(){
  var m=mailModal();
  if(!m||m.style.display==='none')return;
  m.style.display='none';
  m.setAttribute('aria-hidden','true');
  if(mailLastFocus&&mailLastFocus.focus)mailLastFocus.focus();
  mailLastFocus=null;
}
function copyMail(){
  var addr='sourcexex@outlook.com';
  var msg=document.getElementById('mailMsg');
  var ok=function(){msg.textContent='已复制到剪贴板';};
  var bad=function(){msg.textContent='复制失败，长按上面的地址手动选中';};

  if(navigator.clipboard&&navigator.clipboard.writeText){
    try{navigator.clipboard.writeText(addr).then(ok,bad);return;}catch(e){}
  }
  /* http 页面不是安全上下文，clipboard API 不可用，退回 execCommand */
  try{
    var ta=document.createElement('textarea');
    ta.value=addr;
    ta.style.position='fixed';
    ta.style.top='-1000px';
    document.body.appendChild(ta);
    ta.select();
    var done=document.execCommand('copy');
    document.body.removeChild(ta);
    done?ok():bad();
  }catch(e){bad();}
}
document.addEventListener('keydown',function(e){
  var m=mailModal();
  if(!m||m.style.display==='none')return;
  if(e.key==='Escape'){e.preventDefault();closeMail();return;}
  if(e.key!=='Tab')return;
  var f=m.querySelectorAll('button,[href],[tabindex]:not([tabindex="-1"])');
  if(!f.length)return;
  var first=f[0],last=f[f.length-1];
  if(e.shiftKey&&document.activeElement===first){e.preventDefault();last.focus();}
  else if(!e.shiftKey&&document.activeElement===last){e.preventDefault();first.focus();}
});

fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
  document.getElementById('ver').textContent='版本 '+((j&&j.ver)||'未知');
}).catch(function(){
  var v=document.getElementById('ver');if(v)v.textContent='版本 未知（设备未响应）';
});
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 高级：设置 ---------------- */

const char PAGE_SETTINGS[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="theme-color" content="#f6f8fa">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>设置 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap" role="main">
<header><h1>设置</h1><span class="spacer"></span>
<span class="badge" id="badge" role="status" aria-live="polite">…</span></header>

<p class="note" id="warn" role="alert" style="display:none;color:var(--warn)">当前没有上游配置，填一个 WiFi 才能上网。</p>

<div class="tabs" role="tablist" aria-label="设置分类">
  <button class="tab" id="tabBasic" type="button" role="tab" aria-controls="secBasic" aria-selected="true" onclick="setTab('basic')">基础</button>
  <button class="tab" id="tabAdv" type="button" role="tab" aria-controls="secAdvanced" aria-selected="false" onclick="setTab('advanced')">高级</button>
</div>

<div id="secBasic" role="tabpanel" aria-labelledby="tabBasic">

<div class="panel"><div class="hd">上游 WiFi · 2.4GHz</div><div class="bd">
  <form onsubmit="return save(event)" autocomplete="off">
    <div class="row" style="margin-bottom:8px"><input id="ssid" aria-label="上游 SSID" placeholder="SSID" autocomplete="off" autocapitalize="off" autocorrect="off" spellcheck="false" required></div>
    <div class="row" style="margin-bottom:8px"><input id="pass" type="password" aria-label="上游密码" placeholder="密码（开放网络留空）" autocomplete="off"></div>
    <div class="row" style="margin-bottom:10px"><input id="extra" aria-label="额外探针域名" placeholder="额外探针域名，逗号分隔（可留空）" autocomplete="off" autocapitalize="off" spellcheck="false"></div>
    <div class="row"><button class="pri" id="saveBtn" type="submit">保存并连接</button>
      <button id="scanBtn" type="button" onclick="scan()">扫描信号</button></div>
  </form>
  <p class="note" id="msg" role="status" aria-live="polite"></p>
</div></div>

<div class="panel" id="scanPanel" style="display:none">
  <div class="hd">附近的 2.4G 信号</div><div id="list" aria-live="polite"></div>
</div>

<div class="panel"><div class="hd">本机热点</div><div class="bd">
  <div class="kv" style="margin-bottom:12px">
    <span class="k">热点名称</span><span class="mono" id="apssid">—</span>
  </div>
  <div class="row" style="margin-bottom:8px">
    <input id="np1" type="password" aria-label="新热点密码" placeholder="新的热点密码（8-63 位）" autocomplete="new-password">
  </div>
  <div class="row" style="margin-bottom:10px">
    <input id="np2" type="password" aria-label="确认新密码" placeholder="再输一遍确认" autocomplete="new-password">
  </div>
  <div class="row"><button class="pri" id="apBtn" type="button" onclick="saveApPass()">修改热点密码</button></div>
  <p class="note" id="apmsg" role="status" aria-live="polite">改完所有设备都要用新密码重连；忘了只能长按 BOOT 5 秒恢复出厂。</p>
</div></div>

<div class="panel"><div class="hd">快捷访问</div><div class="bd">
  <p class="sec" style="margin-top:0">内置（不可修改）</p>
  <div id="scFixedList"></div>
  <p class="sec" style="margin-top:18px">我的（可增删改）</p>
  <div id="sclist"></div>
  <div class="row" style="margin-top:8px">
    <button type="button" onclick="addSc()">添加</button>
    <button class="pri" id="scBtn" type="button" onclick="saveSc()">保存</button>
  </div>
  <p class="note" id="scmsg" role="status" aria-live="polite">名称 + 链接，最多 8 条，只接受 http(s)；全部删掉就只显示内置入口。</p>
</div></div>

<div class="panel"><div class="hd">外观</div><div class="bd">
  <div class="tabs" style="margin:0">
    <button class="tab" id="thLight" type="button" onclick="setTheme('light')">浅色</button>
    <button class="tab" id="thDark" type="button" onclick="setTheme('dark')">深色</button>
  </div>
</div></div>

</div><!-- /secBasic -->

<div id="secAdvanced" role="tabpanel" aria-labelledby="tabAdv" style="display:none">

<div class="panel"><div class="hd">系统</div><div class="bd kv" id="sys"></div></div>

<div class="panel"><div class="hd">DNS</div><div class="bd kv" id="dns"></div></div>

<div class="panel"><div class="hd">调试</div><div class="bd">
  <div class="row" style="justify-content:space-between;margin-bottom:10px">
    <span class="muted">全局 DNS 劫持（排障用，会打断 HTTPS）</span>
    <button id="wild" type="button" onclick="toggleWild()">…</button>
  </div>
  <div class="row" style="justify-content:space-between;margin-bottom:10px">
    <span class="muted">40MHz 频宽（实验性，重启生效）</span>
    <button id="ht40" type="button" onclick="toggleHt40()">…</button>
  </div>
  <div class="row"><a href="/api/log/dns">DNS 日志</a><a href="/api/log/http">请求日志</a></div>
  <p class="note" id="dbgmsg" role="status" aria-live="polite"></p>
</div></div>

<div class="panel"><div class="hd">危险区</div><div class="bd">
  <button class="danger" id="factoryBtn" type="button" onclick="factory()">恢复出厂设置</button>
  <p class="note">清除上游 WiFi 与已学习的探针域名，重启后进入配置模式。</p>
</div></div>

</div><!-- /secAdvanced -->

<footer><a href="/">返回门户</a><a href="/about">关于</a><a href="/diag">诊断</a></footer>
</div>
<script>
var TOKEN='',WILD=false,HT40=false;
var tokenP=fetch('/api/token',{cache:'no-store'}).then(function(r){return r.json()})
  .then(function(j){TOKEN=(j&&j.t)||'';})
  .catch(function(){TOKEN='';});
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
function post(u,d){
  return tokenP.then(function(){
    if(!TOKEN) throw new Error('no-token');
    d.t=TOKEN;
    return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(r){return r.json()});
  });
}
var savePollTimer=null;
function save(e){
  e.preventDefault();
  var ssid=$('ssid').value.trim();
  if(!ssid){$('msg').textContent='请填写上游 WiFi 名称';return false;}
  var btn=$('saveBtn');
  if(btn)btn.disabled=true;
  $('msg').textContent='已保存，正在连接上游…';
  post('/api/upstream',{ssid:ssid,pass:$('pass').value,extra:$('extra').value})
    .then(function(j){
      if(j&&j.ok){
        if(savePollTimer)clearTimeout(savePollTimer);
        savePollTimer=setTimeout(tick,2000);
        setTimeout(function(){if(btn)btn.disabled=false;},5000);
      }else{
        $('msg').textContent='保存失败：'+esc((j&&j.err)||'参数不合法');
        if(btn)btn.disabled=false;
      }
    }).catch(function(){
      $('msg').textContent='保存失败：网络错误或令牌失效，请刷新页面';
      if(btn)btn.disabled=false;
    });
  return false;
}
var scanning=false;
function scanDone(){
  scanning=false;
  var b=$('scanBtn');
  if(b)b.disabled=false;
}
function scan(){
  if(scanning)return;
  scanning=true;
  var b=$('scanBtn');
  if(b)b.disabled=true;
  $('scanPanel').style.display='';
  var box=$('list');
  box.innerHTML='<div class="item muted">扫描中…约 3-5 秒，期间热点可能短暂中断</div>';
  post('/api/scan',{}).then(function(j){
    if(!j||!j.ok){
      scanDone();
      box.innerHTML='<div class="item muted">'+esc((j&&j.err)||'扫描启动失败')+'，请再点一次「扫描」</div>';
      return;
    }
    pollScan(box,0);
  }).catch(function(){scanDone();box.innerHTML='<div class="item muted">请求失败或令牌失效，请刷新页面</div>';});
}
function pollScan(box,tries){
  fetch('/api/scan/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(j.state==='running'&&tries<40){setTimeout(function(){pollScan(box,tries+1)},400);return;}
    scanDone();
    box.innerHTML='';
    if(j.state==='running'){box.innerHTML='<div class="item muted">扫描超时，请再点一次「扫描」</div>';return;}
    if(j.state==='failed'){box.innerHTML='<div class="item muted">扫描失败，请再点一次「扫描」</div>';return;}
    if(!j.nets||!j.nets.length){box.innerHTML='<div class="item muted">附近没扫到 2.4G 信号，也可以直接手动输入名称</div>';return;}
    j.nets.forEach(function(n){
      var d=document.createElement('div');d.className='item';d.tabIndex=0;d.setAttribute('role','button');
      var s=document.createElement('span');s.textContent=n.ssid||'(未命名)';
      var r=document.createElement('span');r.className='muted mono';
      r.textContent=n.rssi+' dBm'+(n.enc?' 加密':' 开放');
      d.appendChild(s);d.appendChild(r);
      var pick=function(){$('ssid').value=n.ssid;};
      d.onclick=pick;
      d.onkeydown=function(e){if(e.key==='Enter'||e.key===' '){e.preventDefault();pick();}};
      box.appendChild(d);
    });
  }).catch(function(){scanDone();box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
var scRows=[];
function parseSc(raw){
  var out=[];
  (raw||'').split('\n').forEach(function(l){
    var p=l.split('\t');
    if(p.length>=2&&p[0])out.push({n:p[0],u:p[1]});
  });
  return out;
}
function renderSc(){
  var box=$('sclist');box.innerHTML='';
  if(!scRows.length){box.innerHTML='<p class="note">（空，只会显示上面的内置入口）</p>';return;}
  scRows.forEach(function(r,i){
    var d=document.createElement('div');d.className='sc-row';
    var a=document.createElement('input');a.type='text';a.className='sc-name';a.value=r.n;a.placeholder='名称';a.autocomplete='off';a.setAttribute('aria-label','快捷入口名称');
    var b=document.createElement('input');b.type='text';b.className='sc-url';b.value=r.u;b.placeholder='https://…';b.autocomplete='off';b.spellcheck=false;b.setAttribute('aria-label','快捷入口链接');
    var x=document.createElement('button');x.type='button';x.textContent='删';x.setAttribute('aria-label','删除这条快捷入口');
    a.oninput=function(){r.n=a.value;};
    b.oninput=function(){r.u=b.value;};
    x.onclick=function(){scRows.splice(i,1);renderSc();};
    d.appendChild(a);d.appendChild(b);d.appendChild(x);
    box.appendChild(d);
  });
}
function renderScFixed(raw){
  var box=$('scFixedList');box.innerHTML='';
  (raw||'').split('\n').forEach(function(l){
    var p=l.split('\t');
    if(p.length<2||!p[0])return;
    var d=document.createElement('div');d.className='item sc-item';d.style.cursor='default';
    var a=document.createElement('span');a.textContent=p[0];
    var b=document.createElement('span');b.className='muted mono';b.textContent=p[1];
    d.appendChild(a);d.appendChild(b);
    box.appendChild(d);
  });
  if(!box.children.length){box.innerHTML='<p class="note">没有内置入口</p>';}
}
function loadSc(){
  fetch('/api/shortcuts',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    renderScFixed(j.fixed);
    scRows=parseSc(j.custom);renderSc();
  }).catch(function(){
    var b=$('scFixedList');
    if(b)b.innerHTML='<p class="note">读取失败，请刷新页面</p>';
  });
}
function addSc(){
  if(scRows.length>=8)return;
  scRows.push({n:'',u:'https://'});
  renderSc();
}
function saveSc(){
  var raw=scRows.filter(function(r){return r.n.trim()&&r.u.trim();})
    .map(function(r){return r.n.trim()+'\t'+r.u.trim();}).join('\n');
  var btn=$('scBtn');
  if(btn)btn.disabled=true;
  post('/api/shortcuts',{sc:raw}).then(function(j){
    if(btn)btn.disabled=false;
    if(j&&j.ok){scRows=parseSc(j.custom);renderSc();$('scmsg').textContent='已保存';}
    else{$('scmsg').textContent='保存失败：'+esc((j&&j.err)||'有条目格式不对');}
  }).catch(function(){
    if(btn)btn.disabled=false;
    $('scmsg').textContent='保存失败：网络错误或令牌失效，请刷新页面';
  });
}
function saveApPass(){
  var a=$('np1').value,b=$('np2').value;
  if(a.length<8||a.length>63){$('apmsg').textContent='密码需要 8-63 位';return;}
  if(a!==b){$('apmsg').textContent='两次输入不一致';return;}
  var btn=$('apBtn');
  if(btn)btn.disabled=true;
  post('/api/apppass',{pass:a}).then(function(j){
    if(btn)btn.disabled=false;
    if(j&&j.ok){
      $('apmsg').textContent='已修改，请用新密码重新连接热点';
      $('np1').value='';$('np2').value='';
    }else{
      $('apmsg').textContent='修改失败：'+esc((j&&j.err)||'参数不合法');
    }
  }).catch(function(){
    if(btn)btn.disabled=false;
    $('apmsg').textContent='修改失败：网络错误或令牌失效，请刷新页面';
  });
}
function dbg(m){var e=$('dbgmsg');if(e)e.textContent=m;}
function toggleWild(){
  var b=$('wild');
  if(b)b.disabled=true;
  post('/api/debug',{wild:WILD?0:1}).then(function(j){
    if(b)b.disabled=false;
    WILD=!!(j&&j.wild);
    dbg('全局劫持已'+(WILD?'开启':'关闭'));
    render();
  }).catch(function(){if(b)b.disabled=false;dbg('操作失败：网络错误或令牌失效');});
}
function toggleHt40(){
  var b=$('ht40');
  if(b)b.disabled=true;
  post('/api/debug',{ht40:HT40?0:1}).then(function(j){
    if(b)b.disabled=false;
    HT40=!!(j&&j.ht40);
    dbg(j&&j.reboot?'已保存，设备重启中…':'已保存');
    render();
  }).catch(function(){if(b)b.disabled=false;dbg('操作失败：网络错误或令牌失效');});
}
function factory(){
  if(!confirm('确定清除所有配置并重启？'))return;
  var b=$('factoryBtn');
  if(b)b.disabled=true;
  dbg('正在恢复出厂…');
  post('/api/factory',{}).then(function(){
    dbg('已恢复出厂，设备重启中…');
  }).catch(function(){
    if(b)b.disabled=false;
    dbg('操作失败：网络错误或令牌失效');
  });
}
function render(){
  if(!g.j||!g.j.dns)return;
  var b=$('badge');
  b.textContent=g.j.sta?'在线':'上游离线';
  b.className='badge '+(g.j.sta?'ok':'off');
  var m=$('msg');
  if(m&&g.j.sta&&m.textContent.indexOf('正在连接')>=0)m.textContent='已连接上游 WiFi';
  $('warn').style.display=g.j.cfg?'none':'';
  $('apssid').textContent=g.j.ap_ssid||'—';
  $('wild').textContent=WILD?'已开启':'已关闭';
  $('wild').className=WILD?'pri':'';
  $('wild').setAttribute('aria-pressed',WILD?'true':'false');
  $('ht40').textContent=HT40?'已开启':'已关闭';
  $('ht40').className=HT40?'pri':'';
  $('ht40').setAttribute('aria-pressed',HT40?'true':'false');
  var heapKb=(typeof g.j.heap_kb==='number')?g.j.heap_kb:Math.round((g.j.heap||0)/1024);
  var minKb=(typeof g.j.min_heap_kb==='number')?g.j.min_heap_kb:0;
  $('sys').innerHTML=
    '<span class="k">版本</span><span class="mono">'+esc(g.j.ver)+'</span>'+
    '<span class="k">网关地址</span><span class="mono">'+esc(g.j.ap_ip)+'</span>'+
    '<span class="k">上游 SSID</span><span>'+esc(g.j.ssid||'未设置')+'</span>'+
    '<span class="k">上游 IP</span><span class="mono">'+esc(g.j.sta_ip)+'</span>'+
    '<span class="k">上游 DNS</span><span class="mono">'+esc(g.j.up_dns)+'</span>'+
    '<span class="k">在线设备</span><span>'+esc(g.j.clients)+' 台</span>'+
    '<span class="k">运行时长</span><span>'+esc(g.j.uptime_min)+' 分钟</span>'+
    '<span class="k">可用内存</span><span>'+esc(heapKb)+' KB（最低 '+esc(minKb)+' KB）</span>';
  $('dns').innerHTML=
    '<span class="k">劫持</span><span>'+esc(g.j.dns.hij)+' 条</span>'+
    '<span class="k">转发</span><span>'+esc(g.j.dns.fwd)+' 条</span>'+
    '<span class="k">应答</span><span>'+esc(g.j.dns.ans)+' 条</span>'+
    '<span class="k">缓存命中</span><span>'+esc(g.j.dns.cac)+' 条</span>'+
    '<span class="k">超时</span><span>'+esc(g.j.dns.tmo)+' 条</span>'+
    '<span class="k">额外域名</span><span class="mono">'+esc(g.j.extra||'—')+'</span>';
}
var g={j:{}},prefilled=false;
function tick(){
  fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    g.j=j||{};WILD=!!g.j.wild;HT40=!!g.j.ht40;
    if(!prefilled){
      if(document.activeElement!==$('ssid'))$('ssid').value=g.j.ssid||'';
      if(document.activeElement!==$('extra'))$('extra').value=g.j.extra||'';
      prefilled=true;
    }
    render();
  }).catch(function(){
    var b=$('badge');
    if(b){b.textContent='设备离线';b.className='badge off';}
  });
}
var TAB='basic';
function setTab(t){
  TAB=(t==='advanced')?'advanced':'basic';
  var basic=TAB==='basic';
  $('secBasic').style.display=basic?'':'none';
  $('secAdvanced').style.display=basic?'none':'';
  $('tabBasic').className='tab'+(basic?' on':'');
  $('tabAdv').className='tab'+(!basic?' on':'');
  $('tabBasic').setAttribute('aria-selected',basic?'true':'false');
  $('tabAdv').setAttribute('aria-selected',basic?'false':'true');
  try{localStorage.setItem('tab',TAB);}catch(e){}
}
window.__onThemeChange=function(t){
  var l=$('thLight'),d=$('thDark');
  if(l){l.className='tab'+(t==='light'?' on':'');l.setAttribute('aria-pressed',t==='light'?'true':'false');}
  if(d){d.className='tab'+(t==='dark'?' on':'');d.setAttribute('aria-pressed',t==='dark'?'true':'false');}
};
loadSc();tick();setInterval(tick,5000);
try{setTab(localStorage.getItem('tab')||'basic');}catch(e){setTab('basic');}
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 诊断 ---------------- */

const char PAGE_DIAG[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="theme-color" content="#f6f8fa">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>诊断 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap" role="main">
<header><h1>诊断</h1><span class="spacer"></span>
<span class="badge" id="badge" role="status" aria-live="polite">…</span></header>

<div class="panel"><div class="hd">设备能力</div>
  <div class="bd"><pre id="cap">检测中…</pre></div>
</div>

<div class="panel"><div class="hd">吞吐 · 服务器路径</div><div class="bd">
  <div class="row"><button class="pri" id="speedBtn" type="button" onclick="speed()">测速 2 MB</button>
    <span class="muted mono" id="sp" role="status" aria-live="polite"></span></div>
  <p class="note">测的是「ESP32 当服务器」这条路径，受 lwIP 发送窗口限制（约 2.7 Mbps）。
  它不代表你上网的速度，别拿它当上限。</p>
</div></div>

<div class="panel"><div class="hd">吞吐 · 真实转发路径</div><div class="bd">
  <div class="row"><button class="pri" id="natBtn" type="button" onclick="nat()">下载 4 × 1 MB</button>
    <span class="muted mono" id="nt" role="status" aria-live="polite"></span></div>
  <p class="note">从公网 CDN 下载，量的是「设备 ↔ 网关 ↔ 上游」端到端吞吐，这才是看视频的真实带宽。
  失败多半是源站被墙或不允许跨域，换 NATURL 里的地址即可。</p>
</div></div>

<div class="panel"><div class="hd">DNS 自检</div><div class="bd">
  <div class="row"><button id="dnsBtn" type="button" onclick="dnsTest()">运行</button>
    <span class="muted mono" id="st" role="status" aria-live="polite"></span></div>
  <div class="kv" id="dout" aria-live="polite" style="margin-top:10px"></div>
</div></div>

<div class="panel"><div class="hd">延迟</div><div class="bd">
  <div class="row"><button class="pri" id="cLatBtn" type="button" onclick="clientLatency()">测试浏览器 ↔ 网关</button></div>
  <p class="note mono" id="cLat" role="status" aria-live="polite">—</p>

  <div class="row" style="margin-top:12px"><button id="uLatBtn" type="button" onclick="upLatency()">测试网关 ↔ 上游</button></div>
  <p class="note mono" id="uLat" role="status" aria-live="polite">—</p>
  <div class="kv" id="uLatDetail" aria-live="polite"></div>

  <p class="note">浏览器 ↔ 网关是 HTTP 往返；网关 ↔ 上游是 ESP32 做 TCP connect 往返，
  优先测上游 DNS 53/TCP，失败再试网关 80 和 223.5.5.5:443。</p>
</div></div>

<footer><a href="/">返回门户</a><a href="/adv">高级设置</a></footer>
</div>
<script>
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
var TOKEN='';
var tokenP=fetch('/api/token',{cache:'no-store'}).then(function(r){return r.json()})
  .then(function(j){TOKEN=(j&&j.t)||'';})
  .catch(function(){TOKEN='';});

var out=[];
function flush(){$('cap').textContent=out.join('\n');}
function push(s){out.push(s);flush();}
push('UA: '+navigator.userAgent);
push('视口: '+innerWidth+'x'+innerHeight+' @'+devicePixelRatio);
function refreshBadge(){
  fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    var b=$('badge');
    if(!b)return;
    b.textContent=j.sta?'在线':'上游离线';
    b.className='badge '+(j.sta?'ok':'off');
  }).catch(function(){
    var b=$('badge');
    if(b){b.textContent='设备离线';b.className='badge off';}
  });
}
refreshBadge();setInterval(refreshBadge,10000);
var cands=[
 'video/mp4; codecs="avc1.42E01E"',
 'video/mp4; codecs="avc1.640028"',
 'video/mp4; codecs="hvc1.1.6.L93.B0"',
 'video/mp4; codecs="av01.0.05M.08"',
 'video/webm; codecs="vp9"',
 'audio/mp4; codecs="mp4a.40.2"'
];
var ms=window.MediaSource;
cands.forEach(function(c){
  var ok=false;
  try{ok=!!(ms&&MediaSource.isTypeSupported(c));}catch(e){}
  push((ok?'[OK] ':'[--] ')+c);
});
if(navigator.requestMediaKeySystemAccess){
  navigator.requestMediaKeySystemAccess('com.widevine.alpha',[{
    initDataTypes:['cenc'],
    videoCapabilities:[{contentType:'video/mp4; codecs="avc1.42E01E"'}]
  }]).then(function(a){push('[OK] Widevine: '+a.keySystem);},
          function(e){push('[--] Widevine: '+e.name);});
}else{
  push('[--] EME 不可用（DRM 站点无法播放）');
}

var speedBusy=false;
function speed(){
  if(speedBusy)return;
  speedBusy=true;
  var btn=$('speedBtn'),sp=$('sp');
  if(btn)btn.disabled=true;
  sp.textContent='测试中…';
  var t0=performance.now();
  tokenP.then(function(){
    if(!TOKEN)throw new Error('no-token');
    return fetch('/speed?kb=2048&t='+encodeURIComponent(TOKEN)+'&r='+Math.random(),{cache:'no-store'});
  })
    .then(function(r){if(!r.ok)throw new Error('HTTP '+r.status);return r.arrayBuffer();})
    .then(function(b){
      var dt=(performance.now()-t0)/1000;
      if(!(dt>0))dt=0.001;
      if(!b.byteLength){sp.textContent='响应为空';return;}
      var kbs=b.byteLength/1024/dt,mbps=kbs*8/1024;
      var hint=mbps<2?'只够文字/480P':(mbps<4?'480P 稳，720P 勉强':(mbps<8?'720P 可用':'1080P 可试'));
      sp.textContent=mbps.toFixed(1)+' Mbps / '+kbs.toFixed(0)+' KB/s（'+hint+'）';
    }).catch(function(e){sp.textContent='失败：'+((e&&e.message)||e);})
    .then(function(){speedBusy=false;if(btn)btn.disabled=false;});
}

var NATURL='https://cdn.jsdelivr.net/npm/pdfjs-dist@3.11.174/build/pdf.worker.min.js';
var natBusy=false;
function nat(){
  if(natBusy)return;
  natBusy=true;
  var el=$('nt'),btn=$('natBtn');
  if(btn)btn.disabled=true;
  el.textContent='下载中…';
  var t0=performance.now(),bytes=0,n=0;
  function one(){
    return fetch(NATURL+'?r='+Math.random(),{cache:'no-store'})
      .then(function(r){if(!r.ok)throw new Error('HTTP '+r.status);return r.arrayBuffer();})
      .then(function(b){bytes+=b.byteLength;if(++n<4)return one();});
  }
  one().then(function(){
    var dt=(performance.now()-t0)/1000;
    if(!(dt>0))dt=0.001;
    el.textContent=(bytes*8/1048576/dt).toFixed(1)+' Mbps（'+
      (bytes/1048576).toFixed(1)+' MB / '+dt.toFixed(1)+'s）';
  }).catch(function(e){el.textContent='失败：'+((e&&e.message)||e);})
    .then(function(){natBusy=false;if(btn)btn.disabled=false;});
}

var dnsBusy=false;
function dnsTest(){
  if(dnsBusy)return;
  dnsBusy=true;
  var btn=$('dnsBtn');
  if(btn)btn.disabled=true;
  $('st').textContent='测试中…';
  $('dout').innerHTML='';
  tokenP.then(function(){
    if(!TOKEN)throw new Error('no-token');
    var d={t:TOKEN};
    return fetch('/api/selftest',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()});
  }).then(function(r){return r.json()})
    .then(function(j){if(!j||!j.ok)throw new Error('启动失败');poll(0);})
    .catch(function(){
      dnsDone();
      $('dout').innerHTML='<span class="k">结果</span><span>请求失败或令牌失效，请刷新页面重试</span>';
    });

  function dnsDone(){
    dnsBusy=false;
    if(btn)btn.disabled=false;
    $('st').textContent='';
  }
  function poll(n){
    fetch('/api/selftest/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
      if(j.state===1&&n<20){setTimeout(function(){poll(n+1)},400);return;}
      dnsDone();
      var name=(j.state===1)?'超时':({0:'未开始',2:'成功',3:'失败'}[j.state]||'?');
      $('dout').innerHTML=
        '<span class="k">结果</span><span>'+esc(name)+'</span>'+
        '<span class="k">目标</span><span class="mono">'+esc(j.host||'—')+'</span>'+
        '<span class="k">解析 IP</span><span class="mono">'+esc(j.ip)+'</span>'+
        '<span class="k">耗时</span><span>'+esc(j.ms)+' ms</span>';
    }).catch(function(){
      dnsDone();
      $('dout').innerHTML='<span class="k">结果</span><span>读取结果失败</span>';
    });
  }
}

function statsMs(a){
  var min=Math.min.apply(null,a),max=Math.max.apply(null,a),sum=0,j=0;
  for(var i=0;i<a.length;i++){
    sum+=a[i];
    if(i)j+=Math.abs(a[i]-a[i-1]);
  }
  return {
    min:min.toFixed(1),
    avg:(sum/a.length).toFixed(1),
    max:max.toFixed(1),
    jitter:(j/Math.max(1,a.length-1)).toFixed(1)
  };
}

var cLatBusy=false;
function clientLatency(){
  if(cLatBusy)return;
  cLatBusy=true;
  var btn=$('cLatBtn'),el=$('cLat');
  if(btn)btn.disabled=true;
  el.textContent='测试中…';
  var a=[];
  (async function(){
    try{
      for(var i=0;i<10;i++){
        var t=performance.now();
        var r=await fetch('/api/state?r='+Math.random(),{cache:'no-store'});
        if(!r.ok)throw new Error('HTTP '+r.status);
        await r.json();
        a.push(performance.now()-t);
        await new Promise(function(res){setTimeout(res,50);});
      }
      var s=statsMs(a);
      el.textContent='min '+s.min+' / avg '+s.avg+' / max '+s.max+' ms，抖动 '+s.jitter+' ms';
    }catch(e){
      el.textContent='失败：'+((e&&e.message)||e);
    }
    cLatBusy=false;
    if(btn)btn.disabled=false;
  })();
}

function postToken(u,d){
  return tokenP.then(function(){
    if(!TOKEN)throw new Error('no-token');
    d.t=TOKEN;
    return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(r){return r.json()});
  });
}

var uLatBusy=false;
function upLatency(){
  if(uLatBusy)return;
  uLatBusy=true;
  var btn=$('uLatBtn'),el=$('uLat'),detail=$('uLatDetail');
  if(btn)btn.disabled=true;
  el.textContent='测试中…';
  detail.innerHTML='';

  function upDone(){
    uLatBusy=false;
    if(btn)btn.disabled=false;
  }
  function pollUp(n){
    fetch('/api/latency/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
      if(j.state==='running'&&n<30){setTimeout(function(){pollUp(n+1)},300);return;}
      upDone();
      if(j.state==='done'){
        el.textContent='avg '+j.avg_ms+' ms（min '+j.min_ms+' / max '+j.max_ms+'，抖动 '+j.jitter_ms+' ms）';
        detail.innerHTML=
          '<span class="k">目标</span><span class="mono">'+esc(j.target)+'</span>'+
          '<span class="k">样本</span><span>'+esc(j.samples)+'/'+esc(j.attempts)+'</span>';
      }else if(j.state==='failed'){
        el.textContent='失败：'+(j.target||'所有目标不可达');
        detail.innerHTML='<span class="k">样本</span><span>'+esc(j.samples)+'/'+esc(j.attempts)+'</span>';
      }else{
        el.textContent='超时，请重试';
      }
    }).catch(function(){
      upDone();
      el.textContent='读取结果失败';
    });
  }

  postToken('/api/latency',{}).then(function(j){
    if(!j||!j.ok)throw new Error('启动失败');
    pollUp(0);
  }).catch(function(e){
    upDone();
    el.textContent='失败：'+((e&&e.message)||e);
  });
}
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";
