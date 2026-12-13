#pragma once

// LumiIsle 首次配网兜底页（所有型号共用），随 lumi_ble_provision 模块发布。
// 只使用 /json/net 与 /json/cfg API，
// 不加载原始 WLED 设置页、common.js 或 settings.htm。
const char PAGE_lumi_setup[] PROGMEM = R"=====(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#07111f">
<title>光屿配网</title>
<style>
:root{color-scheme:dark;--bg:#07111f;--card:#101b2d;--line:#263950;--text:#f4fbff;--muted:#91a6bb;--cyan:#62d8ff;--pink:#ff6f9f;--ok:#59e39a}
*{box-sizing:border-box}body{margin:0;min-height:100vh;background:radial-gradient(circle at 18% 0%,#123b4b 0,transparent 42%),radial-gradient(circle at 96% 18%,#3b1b3e 0,transparent 38%),var(--bg);color:var(--text);font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif}
main{width:min(520px,100%);margin:0 auto;padding:28px 18px 42px}.brand{display:flex;align-items:center;gap:12px}.orb{width:42px;height:42px;border-radius:50%;background:conic-gradient(from 210deg,#62d8ff,#8f7cff,#ff6f9f,#62d8ff);box-shadow:0 0 30px #35b9ff55}.eyebrow{color:var(--cyan);font-size:12px;letter-spacing:.16em;text-transform:uppercase}.brand h1{margin:2px 0 0;font-size:24px;font-weight:600;letter-spacing:.04em}
h2{font-size:21px;line-height:1.3;margin:34px 0 8px;font-weight:600}.lead{color:var(--muted);margin:0 0 20px}.card{background:#101b2de8;border:1px solid var(--line);border-radius:18px;padding:16px;box-shadow:0 16px 50px #0005}.status{display:flex;align-items:center;gap:9px;color:var(--muted);font-size:13px;margin-bottom:12px}.dot{width:8px;height:8px;border-radius:50%;background:var(--cyan);box-shadow:0 0 12px var(--cyan)}.dot.busy{animation:pulse 1s infinite}.dot.error{background:var(--pink);box-shadow:0 0 12px var(--pink)}
.net{display:flex;width:100%;align-items:center;gap:12px;padding:13px 2px;background:none;border:0;border-top:1px solid #26395080;color:var(--text);text-align:left;font:inherit}.net:first-child{border-top:0}.net:active{opacity:.65}.bars{width:22px;color:var(--cyan);font-size:17px}.name{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.meta{color:var(--muted);font-size:11px}.empty{color:var(--muted);padding:15px 2px}
.actions{display:flex;gap:10px;margin-top:16px}.btn{appearance:none;border:1px solid #62d8ff66;background:#62d8ff18;color:var(--cyan);border-radius:13px;padding:11px 15px;font:inherit;font-weight:600}.btn.secondary{border-color:var(--line);background:#ffffff08;color:var(--muted)}.btn:disabled{opacity:.45}.sheet{display:none;position:fixed;inset:0;background:#020711cc;backdrop-filter:blur(8px);padding:18px;z-index:3}.sheet.open{display:flex;align-items:flex-end}.sheet-card{width:min(520px,100%);margin:0 auto;background:#111e31;border:1px solid var(--line);border-radius:22px;padding:20px}.sheet h3{margin:0 0 4px;font-size:18px}.sheet p{margin:0 0 14px;color:var(--muted);font-size:13px}label{display:block;color:var(--muted);font-size:12px;margin-top:12px}input{width:100%;margin-top:7px;padding:13px;border-radius:12px;border:1px solid var(--line);background:#07111f;color:var(--text);font:inherit;outline:none}input:focus{border-color:var(--cyan)}.sheet-actions{display:flex;justify-content:flex-end;gap:10px;margin-top:18px}.tip{margin-top:16px;color:var(--muted);font-size:12px}.success{text-align:center;padding:28px 10px}.success .orb{width:64px;height:64px;margin:0 auto 16px}.success h2{margin-top:0}
@keyframes pulse{50%{opacity:.3}}@media(prefers-reduced-motion:reduce){.dot.busy{animation:none}}
</style>
</head>
<body>
<main>
  <div class="brand"><div class="orb"></div><div><div class="eyebrow">LumiIsle Setup</div><h1>光屿</h1></div></div>
  <section id="setup">
    <h2>连接家里的 Wi-Fi</h2>
    <p class="lead">这是蓝牙配网失败时的备用方式。选择 2.4 GHz Wi-Fi，输入密码后灯具会自动保存并重启。</p>
    <div class="card">
      <div class="status"><span id="dot" class="dot busy"></span><span id="status">正在搜索附近网络…</span></div>
      <div id="list"><div class="empty">搜索中</div></div>
      <div class="actions"><button id="rescan" class="btn secondary" type="button">重新扫描</button></div>
    </div>
    <p class="tip">热点名称：LumiIsle-AP · 默认密码：guang123<br>建议优先打开「光屿」App，从“添加设备”使用蓝牙配网。</p>
  </section>
  <section id="done" class="success" hidden><div class="orb"></div><h2>已发送网络信息</h2><p class="lead">灯具正在连接 Wi-Fi 并重启。请回到 App 继续添加设备。</p></section>
</main>
<div id="sheet" class="sheet" role="dialog" aria-modal="true">
  <form id="form" class="sheet-card" autocomplete="off">
    <h3>连接 <span id="ssidTitle"></span></h3>
    <p>密码只会写入局域网内的这台灯具。</p>
    <label>网络名称<input id="ssid" name="ssid" maxlength="32" required></label>
    <label>Wi-Fi 密码<input id="psk" name="psk" type="password" maxlength="64" autocomplete="current-password"></label>
    <div class="sheet-actions"><button id="cancel" class="btn secondary" type="button">取消</button><button id="connect" class="btn" type="submit">连接</button></div>
  </form>
</div>
<script>
const $=id=>document.getElementById(id);
let scanning=false, picked='', loops=0;
function setStatus(text,error=false,busy=false){$('status').textContent=text;$('dot').className='dot'+(error?' error':busy?' busy':'')}
function esc(s){return s.replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}
async function scan(){
  if(scanning)return; scanning=true; loops=0; setStatus('正在搜索附近网络…',false,true); $('list').innerHTML='<div class="empty">搜索中</div>';
  for(let i=0;i<12;i++){
    let nets=[];
    try{const r=await fetch('/json/net?t='+Date.now(),{cache:'no-store'});nets=(await r.json()).networks||[]}catch(e){}
    nets=nets.filter(n=>n.ssid).sort((a,b)=>(b.rssi||-999)-(a.rssi||-999));
    if(nets.length){
      const seen=new Set(); const unique=[];
      for(const n of nets){if(!seen.has(n.ssid)){seen.add(n.ssid);unique.push(n)}}
      $('list').innerHTML=unique.map(n=>`<button class="net" type="button" data-ssid="${esc(n.ssid)}"><span class="bars">${bars(n.rssi)}</span><span class="name">${esc(n.ssid)}</span><span class="meta">${n.enc?'加密':'开放'} · CH${n.channel||'?'}</span></button>`).join('');
      setStatus('找到 '+unique.length+' 个网络'); scanning=false; return;
    }
    await new Promise(r=>setTimeout(r,2000));
  }
  setStatus('没有搜索到 Wi-Fi，请靠近路由器后重试',true); scanning=false;
}
function bars(rssi){const r=rssi||-99;return r>=-60?'▂▄▆█':r>=-75?'▂▄▆':'▂▄'}
function openSheet(ssid){picked=ssid;$('ssid').value=ssid;$('ssidTitle').textContent=ssid;$('psk').value='';$('sheet').classList.add('open');setTimeout(()=>$('psk').focus(),80)}
function closeSheet(){$('sheet').classList.remove('open')}
$('list').addEventListener('click',e=>{const b=e.target.closest('.net');if(b)openSheet(b.dataset.ssid)});
$('rescan').addEventListener('click',scan);$('cancel').addEventListener('click',closeSheet);
$('sheet').addEventListener('click',e=>{if(e.target===$('sheet'))closeSheet()});
$('form').addEventListener('submit',async e=>{
  e.preventDefault(); if(!picked)return; $('connect').disabled=true; setStatus('正在发送网络信息…',false,true);
  try{
    const r=await fetch('/json/cfg',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({nw:{ins:[{ssid:picked,psk:$('psk').value}]},rb:true})});
    if(!r.ok)throw new Error('HTTP '+r.status);
    closeSheet();$('setup').hidden=true;$('done').hidden=false;
  }catch(err){$('connect').disabled=false;closeSheet();setStatus('发送失败，请重试',true)}
});
scan();
</script>
</body>
</html>)=====";
