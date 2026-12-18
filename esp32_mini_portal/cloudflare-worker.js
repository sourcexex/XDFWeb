/**
 * 云控接口 —— Cloudflare Workers / EdgeOne 边缘函数通用
 * ============================================================
 * 部署到 Cloudflare Workers（免费套餐足够）或腾讯云 EdgeOne 边缘函数。
 * 需要一个 KV 命名空间（Cloudflare: KV；EdgeOne: KV），绑定变量名 DEVICE_KV。
 *
 * 固件请求：GET  https://<你的域名>/config?dev=CP-A1B2C3D4E5F6
 * 返回 JSON：
 *   {
 *     "authorized": true,               // 使用权开关：false 时设备禁止放行/跳外网
 *     "allow": "a.com,b.com",           // 白名单（逗号分隔；空=不限制）
 *     "block": "youtube.com,facebook.com", // 黑名单（始终优先）
 *     "url": "https://example.com/",   // 放行后跳转目标（可选）
 *     "fw": "4.0.0-cloud",              // 最新固件版本（可选，供设备比对）
 *     "fwurl": "https://<域名>/fw.bin" // 最新固件地址（可选，供设备 OTA）
 *   }
 *
 * ★ 设备首次接入（KV 里没有该 dev）时，会自动新建一条 authorized=false 的记录，
 *   即"默认关闭使用权"，设备收到后显示"暂无使用权，请联系管理员分配"。
 *   管理员在管理页勾选授权并配置名单后，设备每 5 分钟自动同步、无需重启。
 *
 * ── Cloudflare 部署步骤 ──
 * 1. 创建 KV 命名空间，记下 ID；worker 设置里绑定变量 DEVICE_KV 指向它。
 * 2. 把本文件内容贴进 Worker 编辑器，部署。
 * 3. 管理入口：https://<你的域名>/admin?key=<ADMIN_KEY>
 *    把下面的 ADMIN_KEY 改成你自己的随机字符串。
 * 4. 把 https://<你的域名>/config 填进 ESP32「设置→云控→云控接口地址」。
 *
 * ── EdgeOne 边缘函数差异 ──
 * - KV 读取用 edgeone 提供的 KV API（变量名同样取 DEVICE_KV），
 *   把 kvGet/kvPut 两个函数替换成对应 SDK 调用即可，其余逻辑不变。
 * - 若你的 EdgeOne 套餐不提供 KV，可把设备表内嵌为下方 const DEVICES 字典，
 *   改为从内存对象读写（多实例间不共享，单机演示够用）。
 */

const ADMIN_KEY = 'change-me-please';   // ★ 改成随机强密码，否则任何人都能改设备授权

const DEFAULT_HEADERS = {
  'Content-Type': 'application/json; charset=utf-8',
  'Access-Control-Allow-Origin': '*',
  'Cache-Control': 'no-store',
};

function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), { status, headers: DEFAULT_HEADERS });
}

// 新设备的默认记录：关闭使用权
function newDevice(dev) {
  return {
    dev,
    authorized: false,
    allow: '',
    block: '',
    url: '',
    fw: '',
    fwurl: '',
    note: '',
    createdAt: new Date().toISOString(),
    lastSeen: new Date().toISOString(),
  };
}

// KV 抽象：Cloudflare 环境把 env.DEVICE_KV 当作 KV namespace
async function kvGet(env, dev) {
  if (env && env.DEVICE_KV) return await env.DEVICE_KV.get('dev:' + dev, 'json');
  return null; // EdgeOne：在此接入你的 KV/对象存储读取
}
async function kvPut(env, dev, obj) {
  if (env && env.DEVICE_KV) return await env.DEVICE_KV.put('dev:' + dev, JSON.stringify(obj));
  // EdgeOne：在此接入你的 KV/对象存储写入
}
async function kvList(env) {
  if (env && env.DEVICE_KV) {
    const r = await env.DEVICE_KV.list({ prefix: 'dev:' });
    const out = [];
    for (const k of r.keys) {
      const v = await env.DEVICE_KV.get(k.name, 'json');
      if (v) out.push(v);
    }
    return out;
  }
  return [];
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const path = url.pathname;

    // ---- 设备拉配置 ----
    if (path === '/config') {
      const dev = (url.searchParams.get('dev') || '').trim();
      if (!dev) return json({ error: 'missing dev' }, 400);
      let d = await kvGet(env, dev);
      if (!d) {
        // 首次接入：自动建档，默认关闭使用权
        d = newDevice(dev);
        await kvPut(env, dev, d);
      } else {
        d.lastSeen = new Date().toISOString();
        await kvPut(env, dev, d);
      }
      // 只回传固件需要的字段
      return json({
        authorized: !!d.authorized,
        allow: d.allow || '',
        block: d.block || '',
        url: d.url || '',
        fw: d.fw || '',
        fwurl: d.fwurl || '',
      });
    }

    // ---- 管理：列出所有设备 ----
    if (path === '/admin' && url.searchParams.get('key') === ADMIN_KEY) {
      const all = await kvList(env);
      const rows = all.map(d =>
        `<tr><td><code>${esc(d.dev)}</code></td><td>${d.authorized ? '✅ 已授权' : '⛔ 未授权'}</td>` +
        `<td>${esc(d.allow || '-')}</td><td>${esc(d.block || '-')}</td>` +
        `<td>${esc(d.lastSeen || '')}</td><td>${esc(d.note || '')}</td></tr>`
      ).join('');
      return new Response(adminHtml(rows), {
        headers: { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' },
      });
    }

    // ---- 管理：新增/更新设备（POST JSON）----
    if (path === '/admin/set' && request.method === 'POST' && url.searchParams.get('key') === ADMIN_KEY) {
      let body;
      try { body = await request.json(); } catch { return json({ error: 'bad json' }, 400); }
      const dev = (body.dev || '').trim();
      if (!dev) return json({ error: 'missing dev' }, 400);
      let d = (await kvGet(env, dev)) || newDevice(dev);
      if ('authorized' in body) d.authorized = body.authorized === true || body.authorized === 'true';
      if ('allow' in body) d.allow = String(body.allow || '');
      if ('block' in body) d.block = String(body.block || '');
      if ('url' in body) d.url = String(body.url || '');
      if ('fw' in body) d.fw = String(body.fw || '');
      if ('fwurl' in body) d.fwurl = String(body.fwurl || '');
      if ('note' in body) d.note = String(body.note || '');
      await kvPut(env, dev, d);
      return json({ ok: true, device: d });
    }

    // ---- 固件下载代理（可选）：把 fw.bin 放到本 Worker 的静态资源或直接外链 ----
    // 若你的固件外链已可直接访问，此段可删；设备只需能 GET 到 fwurl 即可。

    return json({ error: 'not found' }, 404);
  },
};

function esc(s) {
  return String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

function adminHtml(rows) {
  return `<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>设备云控管理</title>
<style>body{font-family:-apple-system,"PingFang SC",sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:24px}
h1{font-size:20px}table{border-collapse:collapse;width:100%;font-size:13px}
th,td{border:1px solid #334155;padding:8px;text-align:left;word-break:break-all}
th{background:#1e293b}code{color:#7dd3fc}
form{background:#1e293b;padding:16px;border-radius:10px;margin-top:20px;max-width:560px}
label{display:block;margin:8px 0 4px;color:#94a3b8;font-size:13px}
input{width:100%;box-sizing:border-box;padding:8px;border-radius:6px;border:1px solid #334155;background:#0f172a;color:#fff}
button{margin-top:12px;padding:10px 18px;border:0;border-radius:8px;background:#38bdf8;color:#06263a;font-weight:700;cursor:pointer}
.msg{color:#6ee7b7;font-size:13px}</style></head><body>
<h1>设备云控管理</h1><p style="color:#94a3b8;font-size:13px">设备连接后会自动在此出现，默认「未授权」。勾选授权并填名单即可生效，设备每 5 分钟同步。</p>
<table><thead><tr><th>设备 ID</th><th>使用权</th><th>白名单</th><th>黑名单</th><th>最近在线</th><th>备注</th></tr></thead>
<tbody>${rows || '<tr><td colspan="6">暂无设备接入</td></tr>'}</tbody></table>
<h2 style="font-size:16px;margin-top:24px">新增 / 修改设备</h2>
<form id="f">
<label>设备 ID（如 CP-A1B2C3D4E5F6）</label><input name="dev" required>
<label>授权（true / false）</label><input name="authorized" value="false">
<label>白名单（逗号分隔，空=不限制）</label><input name="allow">
<label>黑名单（逗号分隔，空=不屏蔽）</label><input name="block">
<label>跳转网址（可选）</label><input name="url">
<label>最新固件版本 fw（可选）</label><input name="fw">
<label>固件地址 fwurl（可选，https://）</label><input name="fwurl">
<label>备注</label><input name="note">
<button type="submit">保存</button><span class="msg" id="m"></span>
</form>
<script>
const key=new URLSearchParams(location.search).get('key');
document.getElementById('f').onsubmit=async e=>{e.preventDefault();
  const o={};new FormData(e.target).forEach((v,k)=>o[k]=v);
  const r=await fetch('/admin/set?key='+encodeURIComponent(key),{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(o)});
  const j=await r.json();document.getElementById('m').textContent=j.ok?'已保存，设备下次同步生效':'失败：'+JSON.stringify(j);
};
</script></body></html>`;
}
