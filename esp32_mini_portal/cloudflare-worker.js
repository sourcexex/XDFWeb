/**
 * 云控 Worker：设备配置 + 跳转网址 + 固件 OTA + 管理台
 * 绑定 KV：DEVICE_KV
 * 管理入口：/admin?key=<ADMIN_KEY>（线上密钥用 Worker secret ADMIN_KEY，不写进代码）
 */

const ADMIN_KEY = 'change-me-please';
const DEFAULT_URL = 'https://example.com/';
const MAX_FW = 20 * 1024 * 1024;

const H = {
  'Content-Type': 'application/json; charset=utf-8',
  'Cache-Control': 'no-store',
  'Access-Control-Allow-Origin': '*',
};
const j = (o, status = 200) => new Response(JSON.stringify(o), { status, headers: H });
const now = () => new Date().toISOString();
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]);

async function get(env, k) {
  return env && env.DEVICE_KV ? await env.DEVICE_KV.get(k) : null;
}
async function put(env, k, v) {
  if (env && env.DEVICE_KV) await env.DEVICE_KV.put(k, v);
}
async function getJson(env, k) {
  const v = await get(env, k);
  if (!v) return null;
  try { return JSON.parse(v); } catch { return null; }
}
async function putJson(env, k, v) { return put(env, k, JSON.stringify(v)); }

async function listDevices(env) {
  if (!env || !env.DEVICE_KV) return [];
  const out = [];
  let cursor = null;
  do {
    const r = await env.DEVICE_KV.list({ prefix: 'dev:', cursor });
    for (const key of r.keys) {
      const d = await getJson(env, key.name);
      if (d) out.push(d);
    }
    cursor = r.list_complete ? null : r.cursor;
  } while (cursor);
  return out.sort((a, b) => (b.lastSeen || '').localeCompare(a.lastSeen || ''));
}

function newDevice(dev, global) {
  return {
    dev,
    authorized: false,
    allow: '',
    block: '',
    url: global.url || DEFAULT_URL,
    fw: '',
    fwurl: '',
    note: '',
    createdAt: now(),
    lastSeen: now(),
  };
}

function toBase64(buf) {
  const bytes = new Uint8Array(buf);
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000)
    s += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
function fromBase64(b64) {
  const s = atob(b64);
  const u8 = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) u8[i] = s.charCodeAt(i);
  return u8;
}

export default {
  async fetch(request, env) {
    const u = new URL(request.url);
    const key = u.searchParams.get('key');
    const admin = key === (env.ADMIN_KEY || ADMIN_KEY);

    // 设备拉配置
    if (u.pathname === '/config') {
      const dev = (u.searchParams.get('dev') || '').trim();
      if (!dev) return j({ error: 'missing dev' }, 400);
      const global = (await getJson(env, 'cfg:global')) || {};
      const reported = (u.searchParams.get('fw') || '').trim().slice(0, 32);
      let d = await getJson(env, 'dev:' + dev);
      if (!d) {
        d = newDevice(dev, global);
      } else {
        d.lastSeen = now();
      }
      if (reported) d.reportedFw = reported;
      await putJson(env, 'dev:' + dev, d);
      const fwMeta = await getJson(env, 'fw:current');
      return j({
        authorized: !!d.authorized,
        allow: d.allow || '',
        block: d.block || '',
        url: d.url || global.url || '',
        fw: d.fw || fwMeta?.fw || '',
        fwforce: !!fwMeta?.force,
        fwurl: d.fwurl || (fwMeta ? new URL('/fw.bin', request.url).href : ''),
      });
    }

    // 固件下载
    if (u.pathname === '/fw.bin' && request.method === 'GET') {
      const b64 = await get(env, 'fw:bin');
      if (!b64) return new Response('not found', { status: 404 });
      return new Response(fromBase64(b64), {
        headers: { 'Content-Type': 'application/octet-stream', 'Cache-Control': 'no-store' },
      });
    }

    if (!admin) return j({ error: 'forbidden' }, 403);

    // 管理台
    if (u.pathname === '/admin') {
      const all = await listDevices(env);
      const fwMeta = (await getJson(env, 'fw:current')) || {};
      const global = (await getJson(env, 'cfg:global')) || {};
      return new Response(adminHtml(all, fwMeta, global), {
        headers: { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' },
      });
    }

    // 保存设备
    if (u.pathname === '/admin/set' && request.method === 'POST') {
      let b;
      try { b = await request.json(); } catch { return j({ error: 'bad json' }, 400); }
      const dev = (b.dev || '').trim();
      if (!dev) return j({ error: 'missing dev' }, 400);
      const global = (await getJson(env, 'cfg:global')) || {};
      const d = (await getJson(env, 'dev:' + dev)) || newDevice(dev, global);
      for (const f of ['authorized', 'allow', 'block', 'url', 'fw', 'fwurl', 'note'])
        if (f in b) d[f] = f === 'authorized' ? (b[f] === true || b[f] === 'true') : String(b[f] || '');
      await putJson(env, 'dev:' + dev, d);
      return j({ ok: true, device: d });
    }

    // 删除设备
    if (u.pathname === '/admin/del' && request.method === 'POST') {
      const dev = (u.searchParams.get('dev') || '').trim();
      if (env && env.DEVICE_KV) await env.DEVICE_KV.delete('dev:' + dev);
      return j({ ok: true });
    }

    // 全局默认（跳转网址）
    if (u.pathname === '/admin/global' && request.method === 'POST') {
      let b;
      try { b = await request.json(); } catch { return j({ error: 'bad json' }, 400); }
      const global = (await getJson(env, 'cfg:global')) || {};
      if ('url' in b) global.url = String(b.url || '');
      await putJson(env, 'cfg:global', global);
      return j({ ok: true, global });
    }

    // 上传固件：原始二进制 body，?fw=版本号
    if (u.pathname === '/admin/upload' && request.method === 'POST') {
      const ver = (u.searchParams.get('fw') || '').trim();
      if (!ver) return j({ error: 'missing fw' }, 400);
      const buf = await request.arrayBuffer();
      if (!buf.byteLength || buf.byteLength > MAX_FW) return j({ error: 'bad size' }, 400);
      await put(env, 'fw:bin', toBase64(buf));
      const force = u.searchParams.get('force') === '1' || u.searchParams.get('force') === 'true';
      const meta = { fw: ver, size: buf.byteLength, uploadedAt: now(), force };
      await putJson(env, 'fw:current', meta);
      return j({ ok: true, ...meta });
    }

    // 导出备份
    if (u.pathname === '/admin/export') {
      const all = await listDevices(env);
      const global = (await getJson(env, 'cfg:global')) || {};
      const fwMeta = (await getJson(env, 'fw:current')) || {};
      return new Response(JSON.stringify({ global, fw: fwMeta, devices: all }, null, 2), { headers: H });
    }

    return j({ error: 'not found' }, 404);
  },
};

function adminHtml(all, fw, global) {
  const rows = all.map(d => `<tr data-edit="${esc(d.dev)}">
<td><code>${esc(d.dev)}</code></td><td>${d.authorized ? '✅' : '⛔'}</td>
<td>${esc(d.reportedFw || '-')}</td>
<td>${esc(d.url || '-')}</td><td>${esc(d.allow || '-')}</td><td>${esc(d.block || '-')}</td>
<td>${esc((d.lastSeen || '').slice(5, 16).replace('T', ' '))}</td></tr>`).join('');
  const devicesJson = JSON.stringify(all).replace(/</g, '\\u003c');

  return `<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>云控</title><style>
*{box-sizing:border-box}body{margin:0;padding:24px;background:radial-gradient(900px 600px at 70% 20%,#1d2248,#0b0d1b 70%,#070912);color:#eef1ff;font-family:-apple-system,"PingFang SC","Microsoft YaHei",sans-serif}
h1{font-size:20px;margin:0 0 18px}h2{font-size:15px;margin:0 0 12px;color:#9aa4d4}
.card{max-width:940px;margin:0 auto 16px;padding:20px;background:rgba(30,36,66,.75);border:1px solid rgba(160,180,255,.18);border-radius:16px}
table{border-collapse:collapse;width:100%;font-size:12px}th,td{padding:9px;border-bottom:1px solid rgba(255,255,255,.08);text-align:left;word-break:break-all}
th{color:#9aa4d4;font-weight:500}code{color:#8fd3ff}tr[data-edit]{cursor:pointer}tr[data-edit]:hover{background:rgba(130,150,255,.08)}
button,.btn{padding:8px 14px;border:1px solid rgba(160,180,255,.25);border-radius:9px;background:rgba(130,150,255,.18);color:#e6ecff;font-size:13px;cursor:pointer}
button:hover,.btn:hover{background:rgba(130,150,255,.3)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:12px}
label{display:block;font-size:12px;color:#9aa4d4;margin-bottom:5px}
input{width:100%;padding:10px;border-radius:9px;border:1px solid rgba(160,180,255,.2);background:rgba(4,8,22,.5);color:#eef1ff;font-size:14px}
.row{display:flex;gap:10px;align-items:end;flex-wrap:wrap;margin-top:14px}.row>div{flex:1;min-width:150px}
.m{color:#8ff0dc;font-size:12px;min-width:80px}
</style></head><body>
<div class="card"><h1>云控 · ${esc(fw.fw || '未发布固件')}${fw.force ? ' · 强制' : ''}</h1>
<table><thead><tr><th>设备 ID</th><th>授权</th><th>固件</th><th>跳转网址</th><th>白名单</th><th>黑名单</th><th>在线</th></tr></thead><tbody>${rows || '<tr><td colspan="7">暂无设备</td></tr>'}</tbody></table></div>
<div class="card"><h2>设备配置</h2><div class="grid">
<div><label>设备 ID</label><input id="dev"></div>
<div><label>授权</label><input id="authorized" placeholder="true / false"></div>
<div><label>跳转网址</label><input id="url"></div>
<div><label>白名单</label><input id="allow"></div>
<div><label>黑名单</label><input id="block"></div>
<div><label>固件版本</label><input id="fw"></div>
<div><label>固件地址</label><input id="fwurl" placeholder="留空=本站 /fw.bin"></div>
<div><label>备注</label><input id="note"></div></div>
<div class="row"><button id="save">保存</button><button id="del">删除</button><span class="m" id="m1"></span></div></div>
<div class="card"><h2>全局默认</h2><div class="grid"><div><label>默认跳转网址</label><input id="gurl" value="${esc(global.url || '')}"></div></div>
<div class="row"><button id="gsave">保存</button><span class="m" id="m2"></span></div></div>
<div class="card"><h2>固件 OTA</h2><div class="row">
<div><label>版本号</label><input id="fver" value="${esc(fw.fw || '')}"></div>
<div><label>选择固件 .bin</label><input id="ffile" type="file" accept=".bin"></div>
<div><label>强制更新</label><input id="fforce" type="checkbox" style="width:auto;height:auto"></div>
<button id="fup">上传并发布</button><span class="m" id="m3"></span></div>
<div class="row"><a class="btn" href="/fw.bin" target="_blank">下载当前固件</a><span class="m">${fw.size ? (fw.size / 1024).toFixed(0) + ' KB · ' + esc((fw.uploadedAt || '').slice(0, 16).replace('T', ' ')) : ''}</span></div></div>
<script>
const key=new URLSearchParams(location.search).get('key');
const DEVICES=${devicesJson};
const $=id=>document.getElementById(id);
document.querySelectorAll('tr[data-edit]').forEach(b=>b.onclick=()=>{
 const d=DEVICES.find(x=>x.dev===b.dataset.edit);if(!d)return;
 ['dev','authorized','url','allow','block','fw','fwurl','note'].forEach(f=>$(f).value=d[f]??'');
 $('m1').textContent='';
});
$('save').onclick=async()=>{
 const o={};['dev','authorized','url','allow','block','fw','fwurl','note'].forEach(f=>o[f]=$(f).value);
 const r=await fetch('/admin/set?key='+encodeURIComponent(key),{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(o)});
 $('m1').textContent=(await r.json()).ok?'已保存':'失败';location.reload();
};
$('del').onclick=async()=>{
 if(!$('dev').value)return;
 await fetch('/admin/del?key='+encodeURIComponent(key)+'&dev='+encodeURIComponent($('dev').value),{method:'POST'});
 location.reload();
};
$('gsave').onclick=async()=>{
 const r=await fetch('/admin/global?key='+encodeURIComponent(key),{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({url:$('gurl').value})});
 $('m2').textContent=(await r.json()).ok?'已保存':'失败';
};
$('fup').onclick=async()=>{
 const f=$('ffile').files[0];if(!f){$('m3').textContent='选择文件';return;}
 $('m3').textContent='上传中';
 const r=await fetch('/admin/upload?key='+encodeURIComponent(key)+'&fw='+encodeURIComponent($('fver').value)+'&force='+($('fforce').checked?'1':'0'),
  {method:'POST',headers:{'Content-Type':'application/octet-stream'},body:await f.arrayBuffer()});
 const d=await r.json();$('m3').textContent=d.ok?'已发布 '+d.fw:'失败';if(d.ok)location.reload();
};
</script></body></html>`;
}
