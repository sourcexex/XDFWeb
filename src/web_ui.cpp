/*
 * 页面：基础（门户） / 欢迎 / 关于 / 高级 / 诊断 / 已保存
 *
 * 视觉：深色为默认、跟随系统切浅色；无 logo，靠"标题前一个空心圆点"表达连接状态
 *      （连上是绿色，断开是红色）。所有用户数据在 JS 里都要过 esc()，
 *      避免 SSID 之类的东西被当成 HTML 注入。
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
--ph:#8a9199;--modal:rgba(0,0,0,.45);--tabs:#eef1f4}
/* 深色：由 <html data-theme="dark"> 打开 */
html[data-theme="dark"]{--bg:#0b0e14;--glow:rgba(88,166,255,.10);
--panel:#141a24;--panel2:#0f141c;--border:#232c3a;
--fg:#e6edf7;--muted:#8b98ad;
--accent:#58a6ff;--ok:#3fb950;--err:#f85149;--btn:#238636;
--btn-bg:#1b2330;--btn-hover:#243044;--btn-bh:#334155;
--grid-bg:#141a24;--grid-hover:#182031;
--pre-bg:#0a0e15;--pre-fg:#c9d1d9;--hd-bg:rgba(255,255,255,.02);
--ph:#5c6a7e;--modal:rgba(0,0,0,.62);--tabs:#0f141c}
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
.kv{display:grid;grid-template-columns:88px 1fr;gap:8px 14px;font-size:13.5px}
.kv .k{color:var(--muted)}
.mono{font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12.5px}
.muted{color:var(--muted)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;margin-bottom:14px}
.grid a{display:flex;align-items:center;justify-content:center;padding:15px 8px;text-align:center;
border:1px solid var(--border);border-radius:var(--radius-sm);color:var(--fg);background:var(--grid-bg);
font-weight:500;transition:border-color .15s,background .15s}
.grid a:hover{border-color:var(--accent);background:var(--grid-hover);text-decoration:none}
.item{display:flex;justify-content:space-between;gap:10px;padding:10px 16px;
border-bottom:1px solid var(--border);cursor:pointer;font-size:13.5px}
.item:last-child{border-bottom:0}
.item:hover{background:var(--grid-hover)}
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
)HTML";

/* ---------------- 主题脚本 ---------------- */

const char THEME_JS[] = R"JS(/* 主题：默认浅色，选择记在 localStorage */
(function(){
  var t='light';
  try{ if(localStorage.getItem('theme')==='dark') t='dark'; }catch(e){}
  document.documentElement.setAttribute('data-theme',t);
})();
function themeNow(){
  return document.documentElement.getAttribute('data-theme')==='dark'?'dark':'light';
}
function syncThemeBtn(){
  var b=document.getElementById('themeBtn');
  if(!b) return;
  var dark=themeNow()==='dark';
  b.textContent=dark?'☀':'☾';
  var tip=dark?'切换到浅色模式':'切换到深色模式';
  b.title=tip;
  b.setAttribute('aria-label',tip);
}
function setTheme(t){
  document.documentElement.setAttribute('data-theme',t==='dark'?'dark':'light');
  try{ localStorage.setItem('theme',themeNow()); }catch(e){}
  syncThemeBtn();
  if(window.__onThemeChange) window.__onThemeChange(themeNow());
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
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
<div class="hero">
  <h1 class="brand"><span class="status off" id="st"></span>XDF Web</h1>
  <p class="tag">把你的设备接到任意网页</p>
</div>

<form class="search" onsubmit="return go(event)">
  <input id="u" type="text" aria-label="网址或搜索词" placeholder="输入网址或搜索词"
    autocapitalize="off" autocorrect="off" spellcheck="false" inputmode="url">
  <button class="pri" type="submit">打开</button>
</form>

<div class="alert" id="offline" style="display:none">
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
  <div class="bd kv" id="kv"><span class="k">读取中</span><span></span></div>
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
  if(!/^[a-z][a-z0-9+.-]*:\/\//i.test(v)){
    v=/^[\w-]+(\.[\w-]+)+([\/:?#]|$)/.test(v)?'https://'+v:SEARCH+encodeURIComponent(v);
  }
  location.href=v;
  return false;
}
function fillGrid(box, raw){
  box.innerHTML='';
  (raw||'').split('\n').forEach(function(line){
    var p=line.split('\t');
    if(p.length<2||!p[0])return;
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
      '<span class="k">信号</span><span>'+esc(j.rssi)+' dBm</span>'+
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
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>欢迎 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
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
      autocapitalize="off" autocorrect="off" spellcheck="false">
    <button type="button" onclick="scan()">扫描</button>
  </div>
  <div class="row" style="margin-bottom:10px">
    <input id="pass" type="password" aria-label="上游密码" placeholder="密码">
  </div>
  <div class="row">
    <button class="pri" id="go" type="button" onclick="join()">保存并连接</button>
    <span class="muted mono" id="st"></span>
  </div>
  <div id="list" style="margin-top:10px"></div>
  <p class="note" id="msg"></p>
</div></div>

<div class="panel" id="done" style="display:none"><div class="bd">
  <p style="margin:0 0 20px;font-size:20px;text-align:center">Success</p>
  <p style="margin:0 0 10px">已连接上游 WiFi，可以上网了。</p>
  <div class="center"><button class="pri" onclick="location.href='/'">开始浏览</button></div>
</div></div>

<footer><a href="/about">关于</a><a href="/settings">设置</a></footer>
</div>
<script>
var TOKEN='';
var tokenP=fetch('/api/token').then(function(r){return r.json()}).then(function(j){TOKEN=j.t;});
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
function post(u,d){
  return tokenP.then(function(){
    d.t=TOKEN;
    return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(r){return r.json()});
  });
}
function scan(){
  var box=$('list');
  box.innerHTML='<div class="item muted">扫描中…约 3-5 秒，期间热点可能短暂中断</div>';
  fetch('/api/scan',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(!j||!j.ok){
      box.innerHTML='<div class="item muted">'+(j&&j.err?j.err:'扫描启动失败')+'，请再点一次「扫描」</div>';
      return;
    }
    pollScan(box,0);
  }).catch(function(){box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
function pollScan(box,tries){
  fetch('/api/scan/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(j.state==='running'&&tries<25){setTimeout(function(){pollScan(box,tries+1)},400);return;}
    box.innerHTML='';
    if(j.state==='failed'){box.innerHTML='<div class="item muted">扫描失败，请再点一次「扫描」</div>';return;}
    if(!j.nets||!j.nets.length){box.innerHTML='<div class="item muted">附近没扫到 2.4G 信号，也可以直接手动输入名称</div>';return;}
    j.nets.forEach(function(n){
      var d=document.createElement('div');d.className='item';
      var s=document.createElement('span');s.textContent=n.ssid||'(未命名)';
      var r=document.createElement('span');r.className='muted mono';
      r.textContent=n.rssi+' dBm'+(n.enc?' 🔒':'');
      d.appendChild(s);d.appendChild(r);
      d.onclick=function(){$('ssid').value=n.ssid;};
      box.appendChild(d);
    });
  }).catch(function(){box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
function join(){
  var ssid=$('ssid').value.trim();
  if(!ssid){$('msg').textContent='先选一个 WiFi';return;}
  $('go').disabled=true;
  $('st').textContent='连接中…';
  $('msg').textContent='最多等 20 秒';
  post('/api/upstream',{ssid:ssid,pass:$('pass').value}).then(function(j){
    if(!j.ok){fail(j.err||'参数不合法');return;}
    poll(0);
  }).catch(function(){fail('请求失败');});
}
function fail(m){
  $('go').disabled=false;
  $('st').textContent='';
  $('msg').textContent='未能连接：'+m+'。检查密码，或换一个 2.4G 信号重试。';
}
function startSetup(){
  $('intro').style.display='none';
  $('form').style.display='';
}
function ok(){
  $('form').style.display='none';
  $('done').style.display='';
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
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>关于 · XDF Web</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
<div class="hero">
  <h1 class="brand">XDF Web</h1>
  <p class="tag">ESP32 强制门户网关</p>
  <p class="muted mono" id="ver" style="margin-top:6px"></p>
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
    <a href="https://github.com/sourcexex/">GitHub</a>
  </div>
</div></div>

<footer><a href="/">返回门户</a><a href="/diag">诊断</a><a href="/settings">设置</a></footer>
</div>

<div class="modal" id="mailModal" role="dialog" aria-modal="true" aria-label="联系作者"
     style="display:none" onclick="if(event.target===this)closeMail()">
  <div class="modal-card">
    <p class="m-title">联系作者</p>
    <p class="muted" style="margin:0 0 12px;font-size:12.5px">复制下面的地址，用任意邮箱应用发送即可。</p>
    <div class="mailbox" id="mailAddr">sourcexex@outlook.com</div>
    <div class="row" style="margin-top:14px">
      <button class="pri" type="button" onclick="copyMail()">复制地址</button>
      <button type="button" onclick="closeMail()">关闭</button>
    </div>
    <p class="note" id="mailMsg"></p>
  </div>
</div>

<script>
function showMail(){
  document.getElementById('mailModal').style.display='flex';
  document.getElementById('mailMsg').textContent='';
}
function closeMail(){
  document.getElementById('mailModal').style.display='none';
}
function copyMail(){
  var addr='sourcexex@outlook.com';
  var msg=document.getElementById('mailMsg');
  var ok=function(){msg.textContent='已复制到剪贴板';};
  var bad=function(){msg.textContent='复制失败，长按上面的地址手动选中';};

  if(navigator.clipboard&&navigator.clipboard.writeText){
    navigator.clipboard.writeText(addr).then(ok,bad);
    return;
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
document.addEventListener('keydown',function(e){if(e.key==='Escape')closeMail();});

fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
  document.getElementById('ver').textContent='版本 '+j.ver;
}).catch(function(){});
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 高级：设置 ---------------- */

const char PAGE_SETTINGS[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>设置 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
<header><h1>设置</h1><span class="spacer"></span>
<span class="badge" id="badge">…</span></header>

<p class="note" id="warn" style="display:none;color:#d29922">当前没有上游配置，填一个 WiFi 才能上网。</p>

<div class="tabs">
  <button class="tab" id="tabBasic" type="button" onclick="setTab('basic')">基础</button>
  <button class="tab" id="tabAdv" type="button" onclick="setTab('advanced')">高级</button>
</div>

<div id="secBasic">

<div class="panel"><div class="hd">上游 WiFi · 2.4GHz</div><div class="bd">
  <form onsubmit="return save(event)">
    <div class="row" style="margin-bottom:8px"><input id="ssid" aria-label="上游 SSID" placeholder="SSID" required></div>
    <div class="row" style="margin-bottom:8px"><input id="pass" type="password" aria-label="上游密码" placeholder="密码（开放网络留空）"></div>
    <div class="row" style="margin-bottom:10px"><input id="extra" aria-label="额外探针域名" placeholder="额外探针域名，逗号分隔（可留空）"></div>
    <div class="row"><button class="pri" type="submit">保存并连接</button>
      <button type="button" onclick="scan()">扫描信号</button></div>
  </form>
  <p class="note" id="msg"></p>
</div></div>

<div class="panel" id="scanPanel" style="display:none">
  <div class="hd">附近的 2.4G 信号</div><div id="list"></div>
</div>

<div class="panel"><div class="hd">本机热点</div><div class="bd">
  <div class="kv" style="margin-bottom:12px">
    <span class="k">热点名称</span><span class="mono" id="apssid">—</span>
  </div>
  <div class="row" style="margin-bottom:8px">
    <input id="np1" type="password" aria-label="新热点密码" placeholder="新的热点密码（8-63 位）">
  </div>
  <div class="row" style="margin-bottom:10px">
    <input id="np2" type="password" aria-label="确认新密码" placeholder="再输一遍确认">
  </div>
  <div class="row"><button class="pri" type="button" onclick="saveApPass()">修改热点密码</button></div>
  <p class="note" id="apmsg">改完所有设备都要用新密码重连；忘了只能长按 BOOT 5 秒恢复出厂。</p>
</div></div>

<div class="panel"><div class="hd">快捷访问</div><div class="bd">
  <p class="sec" style="margin-top:0">内置（不可修改）</p>
  <div id="scFixedList"></div>
  <p class="sec" style="margin-top:18px">我的（可增删改）</p>
  <div id="sclist"></div>
  <div class="row" style="margin-top:8px">
    <button type="button" onclick="addSc()">添加</button>
    <button class="pri" type="button" onclick="saveSc()">保存</button>
  </div>
  <p class="note" id="scmsg">名称 + 链接，最多 8 条，只接受 http(s)；全部删掉就只显示内置入口。</p>
</div></div>

<div class="panel"><div class="hd">外观</div><div class="bd">
  <div class="tabs" style="margin:0">
    <button class="tab" id="thLight" type="button" onclick="setTheme('light')">浅色</button>
    <button class="tab" id="thDark" type="button" onclick="setTheme('dark')">深色</button>
  </div>
</div></div>

</div><!-- /secBasic -->

<div id="secAdvanced" style="display:none">

<div class="panel"><div class="hd">系统</div><div class="bd kv" id="sys"></div></div>

<div class="panel"><div class="hd">DNS</div><div class="bd kv" id="dns"></div></div>

<div class="panel"><div class="hd">调试</div><div class="bd">
  <div class="row" style="justify-content:space-between;margin-bottom:10px">
    <span class="muted">全局 DNS 劫持（排障用，会打断 HTTPS）</span>
    <button id="wild" onclick="toggleWild()">…</button>
  </div>
  <div class="row" style="justify-content:space-between;margin-bottom:10px">
    <span class="muted">40MHz 频宽（实验性，重启生效）</span>
    <button id="ht40" onclick="toggleHt40()">…</button>
  </div>
  <div class="row"><a href="/api/log/dns">DNS 日志</a><a href="/api/log/http">请求日志</a></div>
</div></div>

<div class="panel"><div class="hd">危险区</div><div class="bd">
  <button class="danger" onclick="factory()">恢复出厂设置</button>
  <p class="note">清除上游 WiFi 与已学习的探针域名，重启后进入配置模式。</p>
</div></div>

</div><!-- /secAdvanced -->

<footer><a href="/">返回门户</a><a href="/about">关于</a><a href="/diag">诊断</a></footer>
</div>
<script>
var TOKEN='',WILD=false,HT40=false;
var tokenP=fetch('/api/token').then(function(r){return r.json()}).then(function(j){TOKEN=j.t;});
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
function post(u,d){
  return tokenP.then(function(){
    d.t=TOKEN;
    return fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(r){return r.json()});
  });
}
function save(e){
  e.preventDefault();
  post('/api/upstream',{ssid:$('ssid').value,pass:$('pass').value,extra:$('extra').value})
    .then(function(j){
      if(j.ok){$('msg').textContent='已保存，正在连接上游…';setTimeout(tick,3000);}
      else{$('msg').textContent='保存失败：'+(j.err||'参数不合法');}
    }).catch(function(){$('msg').textContent='保存失败：网络错误';});
  return false;
}
function scan(){
  $('scanPanel').style.display='';
  var box=$('list');
  box.innerHTML='<div class="item muted">扫描中…约 3-5 秒，期间热点可能短暂中断</div>';
  fetch('/api/scan',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(!j||!j.ok){
      box.innerHTML='<div class="item muted">'+(j&&j.err?j.err:'扫描启动失败')+'，请再点一次「扫描」</div>';
      return;
    }
    pollScan(box,0);
  }).catch(function(){box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
}
function pollScan(box,tries){
  fetch('/api/scan/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    if(j.state==='running'&&tries<25){setTimeout(function(){pollScan(box,tries+1)},400);return;}
    box.innerHTML='';
    if(j.state==='failed'){box.innerHTML='<div class="item muted">扫描失败，请再点一次「扫描」</div>';return;}
    if(!j.nets||!j.nets.length){box.innerHTML='<div class="item muted">附近没扫到 2.4G 信号，也可以直接手动输入名称</div>';return;}
    j.nets.forEach(function(n){
      var d=document.createElement('div');d.className='item';
      var s=document.createElement('span');s.textContent=n.ssid||'(未命名)';
      var r=document.createElement('span');r.className='muted mono';
      r.textContent=n.rssi+' dBm'+(n.enc?' 🔒':'');
      d.appendChild(s);d.appendChild(r);
      d.onclick=function(){$('ssid').value=n.ssid;};
      box.appendChild(d);
    });
  }).catch(function(){box.innerHTML='<div class="item muted">请求失败，请重试</div>';});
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
    var d=document.createElement('div');d.className='row';d.style.marginBottom='8px';
    var a=document.createElement('input');a.value=r.n;a.placeholder='名称';a.style.flex='0 0 32%';
    var b=document.createElement('input');b.value=r.u;b.placeholder='https://…';
    var x=document.createElement('button');x.type='button';x.textContent='删';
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
    var d=document.createElement('div');d.className='item';d.style.cursor='default';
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
  }).catch(function(){});
}
function addSc(){
  if(scRows.length>=8)return;
  scRows.push({n:'',u:'https://'});
  renderSc();
}
function saveSc(){
  var raw=scRows.filter(function(r){return r.n.trim()&&r.u.trim();})
    .map(function(r){return r.n.trim()+'\t'+r.u.trim();}).join('\n');
  post('/api/shortcuts',{sc:raw}).then(function(j){
    if(j.ok){scRows=parseSc(j.custom);renderSc();$('scmsg').textContent='已保存';}
    else{$('scmsg').textContent='保存失败：'+(j.err||'有条目格式不对');}
  });
}
function saveApPass(){
  var a=$('np1').value,b=$('np2').value;
  if(a.length<8||a.length>63){$('apmsg').textContent='密码需要 8-63 位';return;}
  if(a!==b){$('apmsg').textContent='两次输入不一致';return;}
  post('/api/apppass',{pass:a}).then(function(j){
    if(j.ok){
      $('apmsg').textContent='已修改，请用新密码重新连接热点';
      $('np1').value='';$('np2').value='';
    }else{
      $('apmsg').textContent='修改失败：'+(j.err||'参数不合法');
    }
  }).catch(function(){$('apmsg').textContent='修改失败：网络错误';});
}
function toggleWild(){
  post('/api/debug',{wild:WILD?0:1}).then(function(j){WILD=!!j.wild;render();});
}
function toggleHt40(){
  post('/api/debug',{ht40:HT40?0:1}).then(function(j){
    HT40=!!j.ht40;
    $('msg').textContent=j.reboot?'已保存，重启中…':'已保存';
    render();
  });
}
function factory(){
  if(!confirm('确定清除所有配置并重启？'))return;
  post('/api/factory',{}).then(function(){$('msg').textContent='已恢复出厂，设备重启中…';});
}
function render(){
  if(!g.j||!g.j.dns)return;
  var b=$('badge');
  b.textContent=g.j.sta?'在线':'上游离线';
  b.className='badge '+(g.j.sta?'ok':'off');
  $('warn').style.display=g.j.cfg?'none':'';
  $('apssid').textContent=g.j.ap_ssid||'—';
  $('wild').textContent=WILD?'已开启':'关闭';
  $('wild').className=WILD?'pri':'';
  $('ht40').textContent=HT40?'已开启':'关闭';
  $('ht40').className=HT40?'pri':'';
  $('sys').innerHTML=
    '<span class="k">版本</span><span class="mono">'+esc(g.j.ver)+'</span>'+
    '<span class="k">网关地址</span><span class="mono">'+esc(g.j.ap_ip)+'</span>'+
    '<span class="k">上游 SSID</span><span>'+esc(g.j.ssid||'未设置')+'</span>'+
    '<span class="k">上游 IP</span><span class="mono">'+esc(g.j.sta_ip)+'</span>'+
    '<span class="k">上游 DNS</span><span class="mono">'+esc(g.j.up_dns)+'</span>'+
    '<span class="k">在线设备</span><span>'+esc(g.j.clients)+' 台</span>'+
    '<span class="k">运行时长</span><span>'+esc(g.j.uptime_min)+' 分钟</span>'+
    '<span class="k">可用内存</span><span>'+esc(g.j.heap)+' KB</span>';
  $('dns').innerHTML=
    '<span class="k">劫持</span><span>'+esc(g.j.dns.hij)+' 条</span>'+
    '<span class="k">转发</span><span>'+esc(g.j.dns.fwd)+' 条</span>'+
    '<span class="k">应答</span><span>'+esc(g.j.dns.ans)+' 条</span>'+
    '<span class="k">缓存命中</span><span>'+esc(g.j.dns.cac)+' 条</span>'+
    '<span class="k">超时</span><span>'+esc(g.j.dns.tmo)+' 条</span>'+
    '<span class="k">额外域名</span><span class="mono">'+esc(g.j.extra||'—')+'</span>';
}
var g={j:{}};
function tick(){
  fetch('/api/state',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
    g.j=j;WILD=!!j.wild;HT40=!!j.ht40;
    if(!$('ssid').value)$('ssid').value=j.ssid||'';
    if(!$('extra').value)$('extra').value=j.extra||'';
    render();
  }).catch(function(){});
}
var TAB='basic';
function setTab(t){
  TAB=t;
  $('secBasic').style.display=(t==='basic')?'':'none';
  $('secAdvanced').style.display=(t==='advanced')?'':'none';
  $('tabBasic').className='tab'+(t==='basic'?' on':'');
  $('tabAdv').className='tab'+(t==='advanced'?' on':'');
  try{localStorage.setItem('tab',t);}catch(e){}
}
window.__onThemeChange=function(t){
  var l=$('thLight'),d=$('thDark');
  if(l)l.className='tab'+(t==='light'?' on':'');
  if(d)d.className='tab'+(t==='dark'?' on':'');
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
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>诊断 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
<header><h1>诊断</h1><span class="spacer"></span>
<span class="badge" id="badge">…</span></header>

<div class="panel"><div class="hd">设备能力</div>
  <div class="bd"><pre id="cap">检测中…</pre></div>
</div>

<div class="panel"><div class="hd">吞吐 · 服务器路径</div><div class="bd">
  <div class="row"><button class="pri" onclick="speed()">测速 2 MB</button>
    <span class="muted mono" id="sp"></span></div>
  <p class="note">测的是「ESP32 当服务器」这条路径，受 lwIP 发送窗口限制（约 2.7 Mbps）。
  它不代表你上网的速度，别拿它当上限。</p>
</div></div>

<div class="panel"><div class="hd">吞吐 · 真实转发路径</div><div class="bd">
  <div class="row"><button class="pri" onclick="nat()">下载 4 × 1 MB</button>
    <span class="muted mono" id="nt"></span></div>
  <p class="note">从公网 CDN 下载，量的是「设备 ↔ 网关 ↔ 上游」端到端吞吐，这才是看视频的真实带宽。
  失败多半是源站被墙或不允许跨域，换 NATURL 里的地址即可。</p>
</div></div>

<div class="panel"><div class="hd">DNS 自检</div><div class="bd">
  <div class="row"><button onclick="dnsTest()">运行</button>
    <span class="muted mono" id="st"></span></div>
  <div class="kv" id="dout" style="margin-top:10px"></div>
</div></div>

<footer><a href="/">返回门户</a><a href="/adv">高级设置</a></footer>
</div>
<script>
function $(i){return document.getElementById(i)}
function esc(s){return String(s==null?'':s).replace(/[&<>"']/g,function(c){
  return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c];});}
var TOKEN='';
var tokenP=fetch('/api/token').then(function(r){return r.json()}).then(function(j){TOKEN=j.t;});

var out=[];
function flush(){$('cap').textContent=out.join('\n');}
function push(s){out.push(s);flush();}
push('UA: '+navigator.userAgent);
push('视口: '+innerWidth+'x'+innerHeight+' @'+devicePixelRatio);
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

function speed(){
  var sp=$('sp');sp.textContent='测试中…';
  var t0=performance.now();
  fetch('/speed?kb=2048&r='+Math.random(),{cache:'no-store'})
    .then(function(r){return r.arrayBuffer();})
    .then(function(b){
      var dt=(performance.now()-t0)/1000;
      if(!b.byteLength){sp.textContent='响应为空';return;}
      var kbs=b.byteLength/1024/dt,mbps=kbs*8/1024;
      var hint=mbps<2?'只够文字/480P':(mbps<4?'480P 稳，720P 勉强':(mbps<8?'720P 可用':'1080P 可试'));
      sp.textContent=mbps.toFixed(1)+' Mbps / '+kbs.toFixed(0)+' KB/s（'+hint+'）';
    }).catch(function(e){sp.textContent='失败: '+e;});
}

var NATURL='https://cdn.jsdelivr.net/npm/pdfjs-dist@3.11.174/build/pdf.worker.min.js';
function nat(){
  var el=$('nt');el.textContent='下载中…';
  var t0=performance.now(),bytes=0,n=0;
  function one(){
    return fetch(NATURL+'?r='+Math.random(),{cache:'no-store'})
      .then(function(r){return r.arrayBuffer()})
      .then(function(b){bytes+=b.byteLength;if(++n<4)return one();});
  }
  one().then(function(){
    var dt=(performance.now()-t0)/1000;
    el.textContent=(bytes*8/1048576/dt).toFixed(1)+' Mbps（'+
      (bytes/1048576).toFixed(1)+' MB / '+dt.toFixed(1)+'s）';
  }).catch(function(e){el.textContent='失败：'+((e&&e.message)||e);});
}

function dnsTest(){  $('st').textContent='测试中…';
  tokenP.then(function(){
    var d={t:TOKEN};
    return fetch('/api/selftest',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:new URLSearchParams(d).toString()}).then(function(){poll(0);});
  });
  function poll(n){
    fetch('/api/selftest/result',{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){
      if(j.state===1&&n<20){setTimeout(function(){poll(n+1)},400);return;}
      var name={0:'未开始',1:'超时',2:'成功',3:'失败'}[j.state]||'?';
      $('st').textContent='';
      $('dout').innerHTML=
        '<span class="k">结果</span><span>'+esc(name)+'</span>'+
        '<span class="k">目标</span><span class="mono">'+esc(j.ip)+'</span>'+
        '<span class="k">耗时</span><span>'+esc(j.ms)+' ms</span>';
    });
  }
}
</script>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";

/* ---------------- 已保存 ---------------- */

const char PAGE_SAVED[] = R"HTML(<!doctype html>
<html lang="zh-CN"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>已保存 · XDFWeb</title>
<link rel="stylesheet" href="/style.css">
<script src="/theme.js"></script>
</head><body>
<div class="wrap">
<header><h1>XDFWeb</h1></header>
<div class="panel"><div class="bd">
  <p style="margin:0 0 8px">已保存，设备正在重启。</p>
  <p class="note">约 20 秒后重新连接热点，系统会再次弹出门户页。</p>
</div></div>
<footer><a href="/">返回门户</a></footer>
</div>
<button class="themebtn" id="themeBtn" type="button" onclick="toggleTheme()" aria-label="切换主题">☾</button>
</body></html>)HTML";
