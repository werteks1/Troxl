#include "engine/api/MonitorServer.hpp"
#include "engine/optimizer/AutoTuner.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <deque>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace engine::api {

namespace {

constexpr const char* kDashboardHtml = R"HTML(<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Troxl Studio</title>
<style>
:root{
  --bg:#0b0f17;--panel:#111827;--panel2:#161f30;--border:#243045;
  --fg:#e5edf7;--muted:#8b9bb4;--accent:#38bdf8;--accent2:#818cf8;
  --ok:#34d399;--warn:#fbbf24;--bad:#f87171;--cache:#60a5fa;
  --radius:12px;
}
*{box-sizing:border-box}
html,body{height:100%;margin:0;background:var(--bg);color:var(--fg);font:14px/1.5 Inter,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
.app{display:flex;flex-direction:column;min-height:100vh;max-width:1520px;margin:0 auto;padding:14px 16px;gap:14px}
header{display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:12px;background:var(--panel);border:1px solid var(--border);border-radius:var(--radius);padding:12px 16px}
.brand{display:flex;align-items:center;gap:10px;font-weight:700;font-size:16px;letter-spacing:.2px}
.logo{width:28px;height:28px;border-radius:8px;background:linear-gradient(135deg,var(--accent),var(--accent2));display:grid;place-items:center;color:#0b0f17;font-weight:900;font-size:14px}
.badges{display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.pill{display:inline-flex;align-items:center;gap:6px;padding:4px 10px;border-radius:999px;font-size:12px;background:var(--panel2);border:1px solid var(--border);color:var(--muted)}
.dot{width:8px;height:8px;border-radius:50%;background:var(--bad)}
.dot.ok{background:var(--ok);box-shadow:0 0 8px var(--ok)}
.dot.warn{background:var(--warn);box-shadow:0 0 8px var(--warn)}
.srv-bar{display:flex;flex-wrap:wrap;align-items:center;gap:8px}
select,input,textarea,button{background:var(--panel2);color:var(--fg);border:1px solid var(--border);border-radius:8px;padding:7px 11px;font:inherit;outline:none}
select:focus,input:focus,textarea:focus{border-color:var(--accent)}
button{cursor:pointer;font-weight:500;transition:opacity .15s,transform .05s}
button:active{transform:translateY(1px)}
button.primary{background:linear-gradient(135deg,#0ea5e9,#6366f1);border:none;color:#fff}
button.ok{background:#059669;border-color:#10b981;color:#fff}
button.danger{background:#dc2626;border-color:#ef4444;color:#fff}
button.ghost{background:transparent;border-color:var(--border);color:var(--muted)}
button:disabled{opacity:.42;cursor:not-allowed}

.main{display:grid;grid-template-columns:430px 1fr;gap:14px;flex:1;min-height:0}
@media(max-width:1020px){.main{grid-template-columns:1fr}}
.col{display:flex;flex-direction:column;gap:12px;min-height:0}
.card{background:var(--panel);border:1px solid var(--border);border-radius:var(--radius);padding:14px 16px}
.card-head{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px}
.card h2{margin:0;font-size:12px;text-transform:uppercase;letter-spacing:.8px;color:var(--muted);font-weight:600}
.metric-big{font-size:22px;font-weight:700;letter-spacing:-.3px}
.sub{font-size:12px;color:var(--muted)}
.row{display:flex;justify-content:space-between;align-items:baseline;gap:8px;margin:4px 0}
.bar{height:9px;background:#0b1220;border-radius:999px;overflow:hidden;display:flex;margin:6px 0 8px;border:1px solid #1e293b}
.seg{height:100%;transition:width .25s}
.seg.ok{background:var(--ok)}.seg.warn{background:var(--warn)}.seg.bad{background:var(--bad)}.seg.cache{background:var(--cache);opacity:.65}.seg.smt{background:#475569}
.kv-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:8px}
.kv-box{background:var(--panel2);border:1px solid var(--border);border-radius:8px;padding:8px 10px}
.kv-box .k{font-size:11px;color:var(--muted)}.kv-box .v{font-size:14px;font-weight:600;margin-top:2px}
.cores{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;margin-top:8px}
.core{background:var(--panel2);border:1px solid var(--border);border-radius:7px;padding:6px 8px;font-size:11px}
.core.smt{opacity:.68;border-style:dashed}
.core .bar{height:4px;margin:4px 0 0;border:none}
pre.logbox{margin:8px 0 0;padding:10px;background:#070a10;border:1px solid var(--border);border-radius:8px;max-height:170px;overflow:auto;font:11.5px/1.4 ui-monospace,SFMono-Regular,Menlo,monospace;white-space:pre-wrap;color:#9fb0c8}

/* Chat Panel */
.chat-card{display:flex;flex-direction:column;height:calc(100vh - 108px);min-height:540px}
@media(max-width:1020px){.chat-card{height:680px}}
.settings-drawer{background:var(--panel2);border:1px solid var(--border);border-radius:10px;padding:10px 12px;margin-bottom:10px}
.settings-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:10px;margin-top:8px}
.field label{display:flex;justify-content:space-between;font-size:11px;color:var(--muted);margin-bottom:4px}
.field input[type="range"]{width:100%;padding:0;accent-color:var(--accent)}
.field input[type="number"]{width:100%;padding:5px 8px;font-size:13px}
.toggle-row{display:flex;align-items:center;gap:8px;margin-top:6px;font-size:13px;cursor:pointer}
.toggle-row input{width:16px;height:16px;accent-color:var(--accent)}
.messages{flex:1;overflow-y:auto;display:flex;flex-direction:column;gap:10px;padding:6px 2px 10px}
.msg{max-width:92%;padding:10px 13px;border-radius:12px;white-space:pre-wrap;word-break:break-word;font-size:13.5px}
.msg.user{align-self:flex-end;background:linear-gradient(135deg,#1d4ed8,#4f46e5);color:#fff;border-bottom-right-radius:4px}
.msg.assistant{align-self:flex-start;background:var(--panel2);border:1px solid var(--border);border-bottom-left-radius:4px;width:100%;max-width:100%}
.msg.sys{align-self:center;font-size:12px;color:var(--muted);background:transparent;padding:4px}
details.think{background:#0b1220;border:1px solid #24344d;border-radius:8px;padding:6px 10px;margin-bottom:8px;font-size:12px;color:#9fb4d0}
details.think summary{cursor:pointer;color:var(--accent);font-weight:500;user-select:none}
.think-body{margin-top:6px;white-space:pre-wrap;opacity:.9}
.msg-meta{margin-top:6px;font-size:11px;color:var(--muted);display:flex;gap:12px;flex-wrap:wrap}
.composer{display:flex;gap:8px;align-items:flex-end;padding-top:10px;border-top:1px solid var(--border)}
.composer textarea{flex:1;resize:none;min-height:46px;max-height:140px;line-height:1.4}
</style>
</head>
<body>
<div class="app">
  <header>
    <div class="brand">
      <div class="logo">T</div>
      <span>Troxl Studio</span>
      <div class="badges">
        <span class="pill"><span id="sse_dot" class="dot"></span><span id="sse_lbl">SSE</span></span>
        <span class="pill"><span id="srv_dot" class="dot"></span><span id="srv_lbl">Server: Stopped</span></span>
      </div>
    </div>
    <div class="srv-bar">
      <select id="profile_select" style="min-width:255px"></select>
      <button id="btn_start" class="ok" onclick="startSrv()">Start</button>
      <button id="btn_stop" class="danger" onclick="stopSrv()">Stop</button>
    </div>
  </header>

  <div class="main">
    <!-- Left Column: Telemetry -->
    <div class="col">
      <div class="card">
        <div class="card-head"><h2>GPUs (NVML)</h2><span id="ts" class="sub"></span></div>
        <div id="gpus" class="sub">Ожидание данных...</div>
      </div>

      <div class="card">
        <div class="card-head"><h2>Оперативная память (RAM &amp; Swap)</h2><span id="ram_pct" class="sub"></span></div>
        <div id="ram_box" class="sub">Ожидание данных...</div>
      </div>

      <div class="card">
        <div class="card-head"><h2 id="cpu_title">CPU</h2><span id="cpu_total" class="sub"></span></div>
        <div id="cores" class="cores"></div>
      </div>

      <div class="card">
        <details id="log_details">
          <summary style="cursor:pointer;font-size:12px;text-transform:uppercase;letter-spacing:.8px;color:var(--muted);font-weight:600;display:flex;justify-content:space-between;align-items:center">
            <span>Логи llama-server</span>
            <button class="ghost" style="padding:2px 8px;font-size:11px" onclick="event.preventDefault();refreshLogs()">Обновить</button>
          </summary>
          <pre id="logs" class="logbox">(лог пуст)</pre>
        </details>
      </div>
    </div>

    <!-- Right Column: AI Chat -->
    <div class="card chat-card">
      <div class="card-head" style="margin-bottom:8px">
        <h2>Чат с моделью</h2>
        <div style="display:flex;gap:6px">
          <button class="ghost" style="padding:4px 9px;font-size:12px" onclick="toggleSettings()">Настройки</button>
          <button class="ghost" style="padding:4px 9px;font-size:12px" onclick="clearChat()">Очистить</button>
        </div>
      </div>

      <div id="settings_box" class="settings-drawer">
        <div class="field">
          <label><span>System Prompt</span></label>
          <textarea id="sys_prompt" rows="2" style="width:100%;font-size:12.5px" placeholder="Например: Ты полезный и точный технический ассистент. Отвечай по-русски.">Ты полезный и точный ИИ-ассистент. Отвечай ясно и по делу.</textarea>
        </div>
        <div class="settings-grid">
          <div class="field">
            <label><span>Temperature</span><strong id="temp_val">0.70</strong></label>
            <input id="temp" type="range" min="0" max="2" step="0.05" value="0.7" oninput="document.getElementById('temp_val').textContent=Number(this.value).toFixed(2)">
          </div>
          <div class="field">
            <label><span>Top-P</span><strong id="topp_val">0.95</strong></label>
            <input id="top_p" type="range" min="0.05" max="1" step="0.05" value="0.95" oninput="document.getElementById('topp_val').textContent=Number(this.value).toFixed(2)">
          </div>
          <div class="field">
            <label><span>Max Tokens</span></label>
            <input id="max_tokens" type="number" min="64" max="16384" step="64" value="1024">
          </div>
          <div class="field" style="display:flex;align-items:flex-end">
            <label class="toggle-row" style="margin:0;color:var(--fg)">
              <input id="enable_thinking" type="checkbox" checked>
              <span>Рассуждения (Thinking)</span>
            </label>
          </div>
        </div>
      </div>

      <div id="messages" class="messages">
        <div class="msg sys">Запусти профиль (16K / 128K / 256K) кнопкой <b>Start</b> сверху и напиши сообщение.</div>
      </div>

      <div class="composer">
        <textarea id="chat_input" placeholder="Напиши сообщение... (Enter — отправить, Shift+Enter — новая строка)"></textarea>
        <button id="btn_send" class="primary" onclick="sendMessage()">Отправить</button>
        <button id="btn_abort" class="danger" style="display:none" onclick="abortChat()">Стоп</button>
      </div>
    </div>
  </div>
</div>

<script>
let historyMsgs = [];
let abortCtrl = null;
let serverRunning = false;
let serverHealthy = false;

function cls(p){ return p > 88 ? 'bad' : p > 68 ? 'warn' : 'ok'; }
function fmtGiB(mib){ return (mib / 1024).toFixed(2); }
function fmtCtx(c){ return c >= 1024 ? Math.round(c / 1024) + 'K' : String(c); }

function renderMetrics(d){
  document.getElementById('ts').textContent = new Date(d.timestamp_ms).toLocaleTimeString();

  // GPUs
  const gEl = document.getElementById('gpus');
  if(!d.gpus || !d.gpus.length){
    gEl.innerHTML = '<div class="sub">CUDA/NVML GPU не обнаружены</div>';
  } else {
    gEl.innerHTML = d.gpus.map(g => {
      const vp = g.vram_total_mib ? Math.round(100 * g.vram_used_mib / g.vram_total_mib) : 0;
      return `<div style="margin-bottom:10px">
        <div class="row"><strong>[GPU ${g.index}] ${g.name}</strong><span class="sub">${g.temp_c}°C · ${g.power_w}/${g.power_limit_w}W</span></div>
        <div class="row"><span class="metric-big">${fmtGiB(g.vram_used_mib)} <span class="sub">/ ${fmtGiB(g.vram_total_mib)} GiB (${vp}%)</span></span><span class="sub">SM ${g.gpu_util_pct}% · Mem ${g.mem_util_pct}%</span></div>
        <div class="bar"><div class="seg ${cls(vp)}" style="width:${vp}%"></div></div>
        <div class="kv-grid">
          <div class="kv-box"><div class="k">PCIe Link</div><div class="v">Gen${g.pcie_gen} x${g.pcie_width}</div></div>
          <div class="kv-box"><div class="k">PCIe Traffic</div><div class="v">↓${g.pcie_rx_mbs} / ↑${g.pcie_tx_mbs} MB/s</div></div>
        </div>
      </div>`;
    }).join('');
  }

  // RAM & Swap
  const m = d.memory || {};
  const tot = m.ram_total_mib || 1;
  const usedPct = Math.min(100, Math.round(100 * (m.ram_used_mib || 0) / tot));
  const cachePct = Math.min(100 - usedPct, Math.round(100 * (m.ram_cached_mib || 0) / tot));
  const swapPct = m.swap_total_mib ? Math.round(100 * (m.swap_used_mib || 0) / m.swap_total_mib) : 0;
  document.getElementById('ram_pct').textContent = usedPct + '% занято';
  document.getElementById('ram_box').innerHTML = `
    <div class="row">
      <span class="metric-big">${fmtGiB(m.ram_used_mib || 0)} <span class="sub">/ ${fmtGiB(m.ram_total_mib || 0)} GiB</span></span>
      <span class="sub">Доступно: <strong>${fmtGiB(m.ram_available_mib || 0)} GiB</strong></span>
    </div>
    <div class="bar" title="Занято + Page Cache">
      <div class="seg ${cls(usedPct)}" style="width:${usedPct}%"></div>
      <div class="seg cache" style="width:${cachePct}%"></div>
    </div>
    <div class="kv-grid">
      <div class="kv-box"><div class="k">Page Cache / Buffers</div><div class="v">${fmtGiB(m.ram_cached_mib || 0)} GiB</div></div>
      <div class="kv-box"><div class="k">Swap (${swapPct}%)</div><div class="v">${m.swap_used_mib || 0} / ${m.swap_total_mib || 0} MiB</div></div>
    </div>`;

  // CPU
  document.getElementById('cpu_title').textContent = d.cpu.model || 'CPU';
  document.getElementById('cpu_total').textContent = 'Total ' + (d.cpu.total_pct || 0) + '%';
  document.getElementById('cores').innerHTML = (d.cpu.cores || []).map(c => `
    <div class="core ${c.physical ? '' : 'smt'}">
      <div class="row" style="margin:0"><span>cpu${c.id}${c.physical ? '' : '·S'}</span><strong>${c.usage_pct}%</strong></div>
      <div class="bar"><div class="seg ${c.physical ? cls(c.usage_pct) : 'smt'}" style="width:${c.usage_pct}%"></div></div>
    </div>`).join('');

  // Server status
  const s = d.server || {};
  serverRunning = !!s.running;
  document.getElementById('btn_start').disabled = serverRunning;
  document.getElementById('btn_stop').disabled = !serverRunning;
  updateServerBadge(s);
}

function updateServerBadge(s){
  const dot = document.getElementById('srv_dot');
  const lbl = document.getElementById('srv_lbl');
  dot.className = 'dot';
  if(!serverRunning){
    serverHealthy = false;
    lbl.textContent = 'Server: Stopped';
  } else if(serverHealthy){
    dot.classList.add('ok');
    lbl.textContent = `Ready :${s.port || 8081}`;
  } else {
    dot.classList.add('warn');
    lbl.textContent = `Loading model (pid ${s.pid || ''})...`;
  }
}

async function pollHealth(){
  if(!serverRunning){ serverHealthy = false; return; }
  try{
    const r = await fetch('/api/server/health');
    serverHealthy = (r.status === 200);
  } catch(_){ serverHealthy = false; }
}
setInterval(pollHealth, 2000);

async function loadProfiles(){
  const r = await fetch('/api/profiles');
  const list = await r.json();
  const sel = document.getElementById('profile_select');
  sel.innerHTML = list.length
    ? list.map(p => `<option value="${p.profile_key}">${fmtCtx(p.context_size)} · ${p.goal} · ${p.warm_decode_tok_s} t/s (${p.model_arch})</option>`).join('')
    : '<option value="">(нет сохранённых профилей)</option>';
}

async function startSrv(){
  const key = document.getElementById('profile_select').value;
  if(!key) return;
  serverHealthy = false;
  await fetch('/api/server/start', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({profile_key:key})});
  setTimeout(refreshLogs, 1200);
}
async function stopSrv(){
  await fetch('/api/server/stop', {method:'POST'});
  serverHealthy = false;
  setTimeout(refreshLogs, 500);
}
async function refreshLogs(){
  const r = await fetch('/api/server/logs');
  const j = await r.json();
  const el = document.getElementById('logs');
  el.textContent = j.logs || '(лог пуст)';
  el.scrollTop = el.scrollHeight;
}
function toggleSettings(){
  const el = document.getElementById('settings_box');
  el.style.display = el.style.display === 'none' ? 'block' : 'none';
}
function clearChat(){
  historyMsgs = [];
  document.getElementById('messages').innerHTML = '<div class="msg sys">Чат очищен.</div>';
}
function abortChat(){
  if(abortCtrl){ abortCtrl.abort(); abortCtrl = null; }
}

function appendMsg(role, text){
  const box = document.getElementById('messages');
  const div = document.createElement('div');
  div.className = 'msg ' + role;
  div.textContent = text;
  box.appendChild(div);
  box.scrollTop = box.scrollHeight;
  return div;
}

async function sendMessage(){
  const inp = document.getElementById('chat_input');
  const text = inp.value.trim();
  if(!text || abortCtrl) return;
  inp.value = '';

  appendMsg('user', text);
  historyMsgs.push({role:'user', content:text});

  const msgs = [];
  const sys = document.getElementById('sys_prompt').value.trim();
  if(sys) msgs.push({role:'system', content:sys});
  msgs.push(...historyMsgs);

  const thinking = document.getElementById('enable_thinking').checked;
  const payload = {
    model: 'local-model',
    messages: msgs,
    temperature: parseFloat(document.getElementById('temp').value),
    top_p: parseFloat(document.getElementById('top_p').value),
    max_tokens: parseInt(document.getElementById('max_tokens').value, 10) || 1024,
    stream: true,
    stream_options: {include_usage: true},
    timings_per_token: true,
    chat_template_kwargs: {enable_thinking: thinking}
  };

  const box = document.getElementById('messages');
  const aDiv = document.createElement('div');
  aDiv.className = 'msg assistant';
  const thinkDetails = document.createElement('details');
  thinkDetails.className = 'think';
  thinkDetails.style.display = 'none';
  thinkDetails.open = true;
  thinkDetails.innerHTML = '<summary>Рассуждения модели</summary><div class="think-body"></div>';
  const thinkBody = thinkDetails.querySelector('.think-body');
  const ansBody = document.createElement('div');
  const metaDiv = document.createElement('div');
  metaDiv.className = 'msg-meta';
  aDiv.appendChild(thinkDetails);
  aDiv.appendChild(ansBody);
  aDiv.appendChild(metaDiv);
  box.appendChild(aDiv);
  box.scrollTop = box.scrollHeight;

  document.getElementById('btn_send').style.display = 'none';
  document.getElementById('btn_abort').style.display = 'inline-block';
  abortCtrl = new AbortController();

  const t0 = performance.now();
  let tFirst = null;
  let fullAns = '';
  let fullThink = '';
  let lastTimings = null;
  let lastUsage = null;

  try{
    const resp = await fetch('/api/chat', {
      method: 'POST',
      headers: {'Content-Type': 'application/json'},
      body: JSON.stringify(payload),
      signal: abortCtrl.signal
    });
    if(!resp.ok){
      const errTxt = await resp.text();
      ansBody.textContent = `Ошибка (${resp.status}): ${errTxt || 'llama-server не запущен или ещё загружает модель'}`;
    } else {
      const reader = resp.body.getReader();
      const dec = new TextDecoder();
      let buf = '';
      while(true){
        const {value, done} = await reader.read();
        if(done) break;
        buf += dec.decode(value, {stream:true});
        const lines = buf.split('\n');
        buf = lines.pop();
        for(const raw of lines){
          const line = raw.trim();
          if(!line.startsWith('data:')) continue;
          const body = line.slice(5).trim();
          if(body === '[DONE]') continue;
          try{
            const obj = JSON.parse(body);
            if(obj.timings) lastTimings = obj.timings;
            if(obj.usage) lastUsage = obj.usage;
            const delta = obj.choices && obj.choices[0] && obj.choices[0].delta;
            if(delta){
              if(delta.reasoning_content){
                if(tFirst === null) tFirst = performance.now();
                thinkDetails.style.display = 'block';
                fullThink += delta.reasoning_content;
                thinkBody.textContent = fullThink;
              }
              if(delta.content){
                if(tFirst === null) tFirst = performance.now();
                if(fullThink && thinkDetails.open) thinkDetails.open = false;
                fullAns += delta.content;
                ansBody.textContent = fullAns;
              }
              box.scrollTop = box.scrollHeight;
            }
          } catch(_){}
        }
      }
      if(fullAns) historyMsgs.push({role:'assistant', content:fullAns});
      const ttft = tFirst ? ((tFirst - t0) / 1000).toFixed(2) + 's' : '-';
      const pp = lastTimings && lastTimings.prompt_per_second ? lastTimings.prompt_per_second.toFixed(1) + ' t/s' : '-';
      const tg = lastTimings && lastTimings.predicted_per_second ? lastTimings.predicted_per_second.toFixed(1) + ' t/s' : '-';
      const toks = lastUsage ? `${lastUsage.prompt_tokens || 0} in / ${lastUsage.completion_tokens || 0} out` : '';
      metaDiv.textContent = `TTFT: ${ttft} · Prefill: ${pp} · Decode: ${tg} ${toks ? '· ' + toks : ''}`;
    }
  } catch(e){
    if(e.name === 'AbortError'){
      metaDiv.textContent = 'Генерация остановлена пользователем.';
    } else {
      ansBody.textContent = 'Ошибка соединения: ' + e.message;
    }
  } finally {
    abortCtrl = null;
    document.getElementById('btn_send').style.display = 'inline-block';
    document.getElementById('btn_abort').style.display = 'none';
  }
}

document.getElementById('chat_input').addEventListener('keydown', e => {
  if(e.key === 'Enter' && !e.shiftKey){
    e.preventDefault();
    sendMessage();
  }
});

loadProfiles();
refreshLogs();
const es = new EventSource('/api/stream');
es.onopen = () => { document.getElementById('sse_dot').className = 'dot ok'; };
es.onerror = () => { document.getElementById('sse_dot').className = 'dot'; };
es.onmessage = e => { try{ renderMetrics(JSON.parse(e.data)); }catch(_){} };
</script>
</body>
</html>
)HTML";

} // namespace

MonitorServer::MonitorServer(ServeOptions opts) : opts_(std::move(opts)) {}

MonitorServer::~MonitorServer() {
    shutting_down_.store(true);
    stop_managed_server();
}

bool MonitorServer::is_managed_running_locked() {
#ifndef _WIN32
    if (managed_pid_ <= 0) {
        return false;
    }
    int status = 0;
    const pid_t r = waitpid(managed_pid_, &status, WNOHANG);
    if (r == 0) {
        return true;
    }
    managed_pid_ = -1;
    return false;
#else
    return false;
#endif
}

void MonitorServer::stop_managed_server() {
#ifndef _WIN32
    std::lock_guard<std::mutex> lock(proc_mu_);
    if (!is_managed_running_locked()) {
        return;
    }
    const pid_t pid = managed_pid_;
    spdlog::info("Stopping managed llama-server (pid={})...", pid);
    kill(pid, SIGINT);
    for (int i = 0; i < 30; ++i) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) != 0) {
            managed_pid_ = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    kill(pid, SIGKILL);
    int status = 0;
    waitpid(pid, &status, 0);
    managed_pid_ = -1;
#endif
}

nlohmann::json MonitorServer::managed_status_json() {
    std::lock_guard<std::mutex> lock(proc_mu_);
    const bool running = is_managed_running_locked();
    return nlohmann::json{
        {"running", running},
        {"pid", running ? managed_pid_ : 0},
        {"port", opts_.llama_port},
        {"profile_key", active_profile_key_},
        {"model_path", active_model_path_},
    };
}

nlohmann::json MonitorServer::list_profiles_json() const {
    namespace fs = std::filesystem;
    std::vector<optimizer::SavedProfile> profiles;
    std::error_code ec;
    if (fs::exists(opts_.profiles_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(opts_.profiles_dir, ec)) {
            if (entry.path().extension() != ".json") {
                continue;
            }
            const std::string key = entry.path().stem().string();
            if (auto p = optimizer::AutoTuner::load_profile(opts_.profiles_dir, key)) {
                profiles.push_back(std::move(*p));
            }
        }
    }
    std::sort(profiles.begin(), profiles.end(), [](const auto& a, const auto& b) {
        if (a.context_size != b.context_size) {
            return a.context_size < b.context_size;
        }
        return a.profile_key < b.profile_key;
    });

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& p : profiles) {
        arr.push_back({
            {"profile_key", p.profile_key},
            {"model_arch", p.model_arch},
            {"context_size", p.context_size},
            {"goal", p.goal},
            {"warm_decode_tok_s", p.metrics.warm_decode_tok_s},
            {"vram_used_mib", p.metrics.vram_used_mib},
        });
    }
    return arr;
}

std::string MonitorServer::read_log_tail(std::size_t max_lines) const {
    const std::string path =
        active_log_path_.empty()
            ? (std::filesystem::path(opts_.results_dir) / "serve_llama.log").string()
            : active_log_path_;
    std::ifstream in(path);
    if (!in.is_open()) {
        return {};
    }
    std::deque<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(std::move(line));
        if (lines.size() > max_lines) {
            lines.pop_front();
        }
    }
    std::string out;
    for (const auto& l : lines) {
        out += l;
        out += "\n";
    }
    return out;
}

int MonitorServer::run() {
    httplib::Server svr;

    svr.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(kDashboardHtml, "text/html; charset=utf-8");
    });

    svr.Get("/api/metrics", [this](const httplib::Request&, httplib::Response& res) {
        auto j = monitor_.sample().to_json();
        j["server"] = managed_status_json();
        res.set_content(j.dump(), "application/json");
    });

    svr.Get("/api/stream", [this](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_header("Connection", "keep-alive");
        res.set_chunked_content_provider(
            "text/event-stream",
            [this](std::size_t /*offset*/, httplib::DataSink& sink) {
                if (shutting_down_.load() || !sink.is_writable()) {
                    return false;
                }
                auto j = monitor_.sample().to_json();
                j["server"] = managed_status_json();
                const std::string msg = "data: " + j.dump() + "\n\n";
                if (!sink.write(msg.data(), msg.size())) {
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::seconds(1));
                return true;
            });
    });

    svr.Get("/api/profiles", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(list_profiles_json().dump(), "application/json");
    });

    svr.Get("/api/server/health", [this](const httplib::Request&, httplib::Response& res) {
        httplib::Client cli("127.0.0.1", opts_.llama_port);
        cli.set_connection_timeout(1, 0);
        cli.set_read_timeout(2, 0);
        if (auto r = cli.Get("/health")) {
            res.status = r->status;
            res.set_content(r->body, "application/json");
        } else {
            res.status = 503;
            res.set_content(R"({"status":"unavailable"})", "application/json");
        }
    });

    svr.Post("/api/chat", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string req_body = req.body;
        const int llama_port = opts_.llama_port;

        // Быстрая проверка, что llama-server отвечает, до открытия chunked-потока
        {
            httplib::Client probe("127.0.0.1", llama_port);
            probe.set_connection_timeout(1, 0);
            probe.set_read_timeout(2, 0);
            auto hr = probe.Get("/health");
            if (!hr || hr->status != 200) {
                res.status = 503;
                res.set_content("llama-server не готов (запустите профиль и дождитесь статуса Ready)", "text/plain; charset=utf-8");
                return;
            }
        }

        res.set_header("Cache-Control", "no-cache");
        res.set_chunked_content_provider(
            "text/event-stream",
            [req_body, llama_port](std::size_t /*offset*/, httplib::DataSink& sink) {
                httplib::Client cli("127.0.0.1", llama_port);
                cli.set_connection_timeout(5, 0);
                cli.set_read_timeout(300, 0);

                httplib::Request up_req;
                up_req.method = "POST";
                up_req.path = "/v1/chat/completions";
                up_req.body = req_body;
                up_req.set_header("Content-Type", "application/json");
                up_req.content_receiver = [&sink](const char* data, std::size_t len, std::uint64_t, std::uint64_t) {
                    if (!sink.is_writable()) {
                        return false;
                    }
                    return sink.write(data, len);
                };

                cli.send(up_req);
                sink.done();
                return false;
            });
    });

    svr.Get("/api/server/logs", [this](const httplib::Request&, httplib::Response& res) {
        nlohmann::json j = {{"logs", read_log_tail(50)}};
        res.set_content(j.dump(), "application/json");
    });

    svr.Post("/api/server/stop", [this](const httplib::Request&, httplib::Response& res) {
        stop_managed_server();
        res.set_content(managed_status_json().dump(), "application/json");
    });

    svr.Post("/api/server/start", [this](const httplib::Request& req, httplib::Response& res) {
#ifdef _WIN32
        res.status = 501;
        res.set_content(R"({"error":"Process launch not implemented on Windows"})", "application/json");
        return;
#else
        std::string profile_key;
        try {
            const auto body = nlohmann::json::parse(req.body);
            profile_key = body.value("profile_key", "");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error":"Invalid JSON body"})", "application/json");
            return;
        }

        auto saved = optimizer::AutoTuner::load_profile(opts_.profiles_dir, profile_key);
        if (!saved) {
            res.status = 404;
            res.set_content(R"({"error":"Profile not found"})", "application/json");
            return;
        }

        std::lock_guard<std::mutex> lock(proc_mu_);
        if (is_managed_running_locked()) {
            res.status = 409;
            res.set_content(R"({"error":"llama-server is already running"})", "application/json");
            return;
        }

        std::filesystem::create_directories(opts_.results_dir);
        const std::string log_path = (std::filesystem::path(opts_.results_dir) / "serve_llama.log").string();

        std::vector<std::string> argv_str;
        argv_str.push_back(opts_.server_bin);
        argv_str.push_back("--host");
        argv_str.push_back("0.0.0.0");
        argv_str.push_back("--port");
        argv_str.push_back(std::to_string(opts_.llama_port));
        argv_str.push_back("-m");
        argv_str.push_back(saved->model_path);
        for (const auto& a : saved->config.to_llama_server_args()) {
            argv_str.push_back(a);
        }

        std::vector<char*> argv_ptr;
        argv_ptr.reserve(argv_str.size() + 1);
        for (auto& s : argv_str) {
            argv_ptr.push_back(s.data());
        }
        argv_ptr.push_back(nullptr);

        const pid_t pid = fork();
        if (pid < 0) {
            res.status = 500;
            res.set_content(R"({"error":"fork() failed"})", "application/json");
            return;
        }
        if (pid == 0) {
            const int fd = open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                dup2(fd, STDERR_FILENO);
                close(fd);
            }
            execvp(argv_ptr[0], argv_ptr.data());
            _exit(127);
        }

        managed_pid_ = pid;
        active_profile_key_ = saved->profile_key;
        active_model_path_ = saved->model_path;
        active_log_path_ = log_path;
        spdlog::info("Started llama-server pid={} for profile {}", pid, active_profile_key_);

        res.set_content(nlohmann::json{
            {"running", true},
            {"pid", pid},
            {"port", opts_.llama_port},
            {"profile_key", active_profile_key_},
        }.dump(), "application/json");
#endif
    });

    spdlog::info("Troxl Studio MonitorServer listening on http://{}:{}", opts_.host, opts_.port);
    const bool ok = svr.listen(opts_.host, opts_.port);
    return ok ? 0 : 1;
}

} // namespace engine::api
