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
<link rel="icon" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'%3E%3Crect width='32' height='32' rx='8' fill='%23f4f4f5'/%3E%3Ctext x='16' y='22' text-anchor='middle' font-family='sans-serif' font-weight='700' font-size='18' fill='%2309090b'%3ET%3C/text%3E%3C/svg%3E">
<title>Troxl</title>
<style>
:root{
  --bg:#09090b;
  --surface:#101013;
  --surface-2:#17171b;
  --surface-3:#202026;
  --border:rgba(255,255,255,0.08);
  --border-strong:rgba(255,255,255,0.15);
  --fg:#f4f4f5;
  --fg-2:#a1a1aa;
  --fg-3:#71717a;
  --ok:#22c55e;
  --warn:#eab308;
  --bad:#ef4444;
  --cache:#60a5fa;
  --mono:ui-monospace,"SF Mono",SFMono-Regular,Menlo,Consolas,monospace;
  --sans:-apple-system,BlinkMacSystemFont,"SF Pro Text","Segoe UI",Roboto,sans-serif;
}
*{box-sizing:border-box}
html,body{height:100%;margin:0;background:var(--bg);color:var(--fg);font:13.5px/1.55 var(--sans);-webkit-font-smoothing:antialiased}
button,input,textarea,select{font:inherit;color:inherit}
.num{font-family:var(--mono);font-variant-numeric:tabular-nums}

/* App Shell */
.shell{display:flex;flex-direction:column;height:100dvh;overflow:hidden}
.topbar{height:52px;flex-shrink:0;display:flex;align-items:center;justify-content:space-between;gap:12px;padding:0 16px;background:var(--surface);border-bottom:1px solid var(--border)}
.brand{display:flex;align-items:center;gap:10px}
.mark{width:24px;height:24px;border-radius:6px;background:var(--fg);color:var(--bg);display:grid;place-items:center;font-weight:700;font-size:13px;letter-spacing:-.5px}
.brand-name{font-weight:600;font-size:14px;letter-spacing:-.2px}
.status-chip{display:inline-flex;align-items:center;gap:6px;padding:3px 9px;border-radius:999px;font-size:12px;color:var(--fg-2);background:var(--surface-2);border:1px solid var(--border)}
.dot{width:7px;height:7px;border-radius:50%;background:var(--fg-3)}
.dot.ok{background:var(--ok)}
.dot.warn{background:var(--warn);animation:pulse 1.4s ease-in-out infinite}
.dot.bad{background:var(--bad)}
@keyframes pulse{0%,100%{opacity:1}50%{opacity:.35}}

.topbar-controls{display:flex;align-items:center;gap:8px}
.seg-group{display:inline-flex;padding:2px;background:var(--bg);border:1px solid var(--border);border-radius:8px;gap:2px}
.seg-btn{border:none;background:transparent;color:var(--fg-2);padding:4px 10px;border-radius:6px;font-size:12px;font-weight:500;cursor:pointer;transition:background .12s,color .12s;white-space:nowrap}
.seg-btn:hover{color:var(--fg)}
.seg-btn.active{background:var(--surface-3);color:var(--fg)}
.seg-btn small{color:var(--fg-3);font-weight:400;margin-left:4px}
.seg-btn.active small{color:var(--fg-2)}

.btn{display:inline-flex;align-items:center;gap:6px;height:30px;padding:0 12px;border-radius:7px;border:1px solid var(--border-strong);background:var(--surface-2);color:var(--fg);font-size:12.5px;font-weight:500;cursor:pointer;transition:background .12s,border-color .12s;white-space:nowrap}
.btn:hover:not(:disabled){background:var(--surface-3)}
.btn:disabled{opacity:.38;cursor:not-allowed}
.btn.primary{background:var(--fg);color:var(--bg);border-color:var(--fg)}
.btn.primary:hover:not(:disabled){background:#e4e4e7}
.btn.danger{background:rgba(239,68,68,.12);color:#fca5a5;border-color:rgba(239,68,68,.3)}
.btn.danger:hover:not(:disabled){background:rgba(239,68,68,.2)}
.btn.icon{padding:0 8px;color:var(--fg-2);border-color:var(--border);background:transparent}
.btn.icon:hover:not(:disabled){color:var(--fg);background:var(--surface-2)}
.btn.icon.active{color:var(--fg);background:var(--surface-3);border-color:var(--border-strong)}

/* Workspace Split Pane */
.workspace{display:grid;grid-template-columns:348px 1fr;flex:1;min-height:0}
@media(max-width:960px){
  .shell{height:auto;min-height:100dvh;overflow:auto}
  .workspace{grid-template-columns:1fr}
  .sidebar{border-right:none;border-bottom:1px solid var(--border);max-height:none}
  .chat-pane{min-height:72dvh}
}

/* Sidebar: Telemetry */
.sidebar{background:var(--surface);border-right:1px solid var(--border);overflow-y:auto;display:flex;flex-direction:column}
.sec{padding:14px 16px;border-bottom:1px solid var(--border)}
.sec-head{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px}
.sec-title{font-size:12px;font-weight:600;color:var(--fg-2);display:flex;align-items:center;gap:6px}
.sec-meta{font-size:11.5px;color:var(--fg-3)}

.big-row{display:flex;align-items:baseline;justify-content:space-between;gap:8px}
.big-val{font-size:20px;font-weight:600;letter-spacing:-.4px}
.big-unit{font-size:12px;color:var(--fg-3);font-weight:400}

.meter{height:5px;background:var(--surface-3);border-radius:999px;overflow:hidden;display:flex;margin:8px 0 10px}
.meter-fill{height:100%;transition:width .25s ease}
.meter-fill.ok{background:var(--fg)}
.meter-fill.warn{background:var(--warn)}
.meter-fill.bad{background:var(--bad)}
.meter-fill.cache{background:var(--cache);opacity:.55}

.stat-list{display:grid;grid-template-columns:1fr 1fr;gap:6px 12px;font-size:12px}
.stat-item{display:flex;justify-content:space-between;align-items:baseline;padding:2px 0}
.stat-k{color:var(--fg-3)}
.stat-v{color:var(--fg);font-weight:500}

/* Compact CPU Core Bars */
.cpu-bars{display:grid;grid-template-columns:repeat(6,1fr);gap:6px;margin-top:8px}
.cpu-col{display:flex;flex-direction:column;align-items:center;gap:4px}
.cpu-track{width:100%;height:34px;background:var(--surface-2);border:1px solid var(--border);border-radius:5px;display:flex;align-items:flex-end;overflow:hidden;padding:2px}
.cpu-bar{width:100%;border-radius:3px;background:var(--fg);transition:height .25s ease;min-height:2px}
.cpu-bar.warn{background:var(--warn)}
.cpu-bar.bad{background:var(--bad)}
.cpu-bar.smt{background:var(--fg-3);opacity:.65}
.cpu-lbl{font-size:10.5px;color:var(--fg-3)}
.cpu-sub-head{font-size:11px;color:var(--fg-3);margin-top:10px;display:flex;justify-content:space-between}

/* Logs Disclosure */
.log-toggle{width:100%;background:none;border:none;padding:0;display:flex;align-items:center;justify-content:space-between;cursor:pointer;color:var(--fg-2);font-size:12px;font-weight:600}
.log-pre{margin:10px 0 0;padding:10px;background:var(--bg);border:1px solid var(--border);border-radius:8px;max-height:180px;overflow:auto;font:11px/1.45 var(--mono);color:var(--fg-2);white-space:pre-wrap;display:none}
.log-pre.open{display:block}

/* Chat Pane */
.chat-pane{display:flex;flex-direction:column;min-height:0;background:var(--bg);position:relative}
.chat-head{height:44px;flex-shrink:0;display:flex;align-items:center;justify-content:space-between;padding:0 20px;border-bottom:1px solid var(--border);background:var(--bg)}
.chat-head-left{display:flex;align-items:center;gap:10px;font-size:12.5px;color:var(--fg-2)}
.chat-head-right{display:flex;align-items:center;gap:6px}

.settings-panel{display:none;flex-shrink:0;padding:14px 20px;background:var(--surface);border-bottom:1px solid var(--border)}
.settings-panel.open{display:block}
.settings-inner{max-width:760px;margin:0 auto;display:flex;flex-direction:column;gap:12px}
.s-grid{display:grid;grid-template-columns:repeat(4,1fr);gap:12px}
@media(max-width:720px){.s-grid{grid-template-columns:1fr 1fr}}
.s-field label{display:flex;justify-content:space-between;font-size:11.5px;color:var(--fg-2);margin-bottom:5px}
.s-field textarea,.s-field input[type="number"]{width:100%;background:var(--bg);border:1px solid var(--border-strong);border-radius:7px;padding:7px 10px;font-size:12.5px;outline:none}
.s-field textarea:focus,.s-field input[type="number"]:focus{border-color:var(--fg-2)}
.s-field input[type="range"]{width:100%;accent-color:var(--fg);cursor:pointer}
.switch-wrap{display:flex;align-items:center;gap:8px;height:32px;font-size:12.5px;color:var(--fg);cursor:pointer;user-select:none}
.switch-wrap input{width:15px;height:15px;accent-color:var(--fg);cursor:pointer}

.chat-scroll{flex:1;overflow-y:auto;padding:24px 20px 16px}
.chat-col{max-width:760px;margin:0 auto;display:flex;flex-direction:column;gap:18px}

/* Empty State */
.empty-state{margin:auto;padding:48px 16px;text-align:center;max-width:460px}
.empty-title{font-size:17px;font-weight:600;letter-spacing:-.3px;margin:0 0 6px;text-wrap:balance}
.empty-desc{font-size:13px;color:var(--fg-2);margin:0 0 18px;text-wrap:balance}
.prompt-chips{display:flex;flex-wrap:wrap;justify-content:center;gap:8px}
.chip{background:var(--surface);border:1px solid var(--border);border-radius:999px;padding:6px 12px;font-size:12px;color:var(--fg-2);cursor:pointer;transition:border-color .12s,color .12s}
.chip:hover{border-color:var(--border-strong);color:var(--fg)}

/* Messages */
.msg-row{display:flex;flex-direction:column;gap:4px}
.msg-row.user{align-items:flex-end}
.msg-bubble{max-width:82%;padding:10px 14px;border-radius:14px;border-bottom-right-radius:4px;background:var(--surface-3);color:var(--fg);white-space:pre-wrap;word-break:break-word;font-size:13.5px}
.msg-assistant{width:100%;color:var(--fg);font-size:14px;line-height:1.65;word-break:break-word}
.msg-assistant p{margin:0 0 10px}
.msg-assistant p:last-child{margin-bottom:0}
.msg-assistant code{font-family:var(--mono);font-size:12.5px;background:var(--surface-2);border:1px solid var(--border);padding:1px 5px;border-radius:5px}
.msg-assistant pre{margin:10px 0;padding:12px 14px;background:var(--surface);border:1px solid var(--border);border-radius:9px;overflow-x:auto}
.msg-assistant pre code{background:none;border:none;padding:0;font-size:12.5px;line-height:1.5;color:#e4e4e7}
.think-box{margin:0 0 10px;border-left:2px solid var(--border-strong);padding:2px 0 2px 12px}
.think-box summary{cursor:pointer;font-size:12px;color:var(--fg-3);user-select:none;list-style:none;display:inline-flex;align-items:center;gap:6px}
.think-box summary:hover{color:var(--fg-2)}
.think-text{margin-top:6px;font-size:12.5px;line-height:1.55;color:var(--fg-3);white-space:pre-wrap}
.msg-foot{font-size:11.5px;color:var(--fg-3);display:flex;gap:12px;flex-wrap:wrap;margin-top:6px}

/* Composer */
.composer-wrap{flex-shrink:0;padding:12px 20px 18px;background:var(--bg)}
.composer{max-width:760px;margin:0 auto;background:var(--surface);border:1px solid var(--border-strong);border-radius:14px;padding:10px 12px;display:flex;flex-direction:column;gap:8px;transition:border-color .15s}
.composer:focus-within{border-color:rgba(255,255,255,.28)}
.composer textarea{width:100%;background:transparent;border:none;outline:none;resize:none;min-height:24px;max-height:160px;font-size:14px;line-height:1.5;color:var(--fg)}
.composer textarea::placeholder{color:var(--fg-3)}
.composer-bar{display:flex;align-items:center;justify-content:space-between;gap:8px}
.composer-hint{font-size:11.5px;color:var(--fg-3);display:flex;align-items:center;gap:10px}
</style>
</head>
<body>
<div class="shell">
  <header class="topbar">
    <div class="brand">
      <div class="mark">T</div>
      <span class="brand-name">Troxl</span>
      <span class="status-chip"><span id="sse_dot" class="dot"></span><span id="sse_lbl">Live</span></span>
      <span class="status-chip"><span id="srv_dot" class="dot"></span><span id="srv_lbl">Остановлен</span></span>
    </div>
    <div class="topbar-controls">
      <div id="preset_group" class="seg-group" role="radiogroup" aria-label="Пресет контекста"></div>
      <button id="btn_start" class="btn primary" onclick="startSrv()">
        <svg width="12" height="12" viewBox="0 0 24 24" fill="currentColor"><polygon points="6 4 20 12 6 20 6 4"/></svg>
        Запустить
      </button>
      <button id="btn_stop" class="btn danger" style="display:none" onclick="stopSrv()">
        <svg width="12" height="12" viewBox="0 0 24 24" fill="currentColor"><rect x="5" y="5" width="14" height="14" rx="2"/></svg>
        Остановить
      </button>
    </div>
  </header>

  <div class="workspace">
    <!-- Left Sidebar: Hardware Telemetry -->
    <aside class="sidebar">
      <section class="sec">
        <div class="sec-head">
          <div class="sec-title">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><rect x="3" y="5" width="18" height="14" rx="2"/><path d="M7 9h4v6H7zM15 9h2M15 13h2"/></svg>
            GPU
          </div>
          <span id="ts" class="sec-meta num"></span>
        </div>
        <div id="gpus" class="sec-meta">Подключение к NVML...</div>
      </section>

      <section class="sec">
        <div class="sec-head">
          <div class="sec-title">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><rect x="3" y="6" width="18" height="12" rx="2"/><path d="M7 10v4M11 10v4M15 10v4M7 6V4M12 6V4M17 6V4M7 20v-2M12 20v-2M17 20v-2"/></svg>
            Оперативная память
          </div>
          <span id="ram_pct" class="sec-meta num"></span>
        </div>
        <div id="ram_box" class="sec-meta">Чтение /proc/meminfo...</div>
      </section>

      <section class="sec">
        <div class="sec-head">
          <div class="sec-title">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><rect x="6" y="6" width="12" height="12" rx="2"/><path d="M9 2v4M15 2v4M9 18v4M15 18v4M2 9h4M2 15h4M18 9h4M18 15h4"/></svg>
            <span id="cpu_title">CPU</span>
          </div>
          <span id="cpu_total" class="sec-meta num"></span>
        </div>
        <div class="cpu-sub-head" style="margin-top:0"><span>Физические ядра</span><span id="phys_avg" class="num"></span></div>
        <div id="cores_phys" class="cpu-bars"></div>
        <div id="smt_wrap" style="display:none">
          <div class="cpu-sub-head"><span>SMT потоки</span><span id="smt_avg" class="num"></span></div>
          <div id="cores_smt" class="cpu-bars"></div>
        </div>
      </section>

      <section class="sec" style="border-bottom:none">
        <button class="log-toggle" onclick="toggleLogs()">
          <span style="display:inline-flex;align-items:center;gap:6px">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><polyline points="4 17 10 11 4 5"/><line x1="12" y1="19" x2="20" y2="19"/></svg>
            Логи llama-server
          </span>
          <span id="log_arrow" class="sec-meta">Показать</span>
        </button>
        <pre id="logs" class="log-pre">(лог пуст)</pre>
      </section>
    </aside>

    <!-- Right Main Pane: Chat Workbench -->
    <main class="chat-pane">
      <div class="chat-head">
        <div class="chat-head-left">
          <span id="active_model_lbl">Qwen4-35B-A3B</span>
          <span id="think_badge" class="status-chip" style="padding:2px 8px;font-size:11px">Thinking: Вкл</span>
        </div>
        <div class="chat-head-right">
          <button id="btn_settings" class="btn icon" onclick="toggleSettings()" title="Настройки генерации">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9c.26.6.85 1 1.51 1H21a2 2 0 1 1 0 4h-.09c-.66 0-1.25.4-1.51 1z"/></svg>
            Настройки
          </button>
          <button class="btn icon" onclick="clearChat()" title="Новый диалог">
            <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8"><path d="M3 6h18M8 6V4h8v2M19 6l-1 14H6L5 6"/></svg>
            Очистить
          </button>
        </div>
      </div>

      <div id="settings_panel" class="settings-panel">
        <div class="settings-inner">
          <div class="s-field">
            <label><span>Системный промпт</span></label>
            <textarea id="sys_prompt" rows="2" placeholder="Инструкция для модели...">Ты точный и лаконичный технический ассистент. Отвечай по-русски.</textarea>
          </div>
          <div class="s-grid">
            <div class="s-field">
              <label><span>Температура</span><span id="temp_val" class="num">0.70</span></label>
              <input id="temp" type="range" min="0" max="2" step="0.05" value="0.7" oninput="document.getElementById('temp_val').textContent=Number(this.value).toFixed(2)">
            </div>
            <div class="s-field">
              <label><span>Top-P</span><span id="topp_val" class="num">0.95</span></label>
              <input id="top_p" type="range" min="0.05" max="1" step="0.05" value="0.95" oninput="document.getElementById('topp_val').textContent=Number(this.value).toFixed(2)">
            </div>
            <div class="s-field">
              <label><span>Max Tokens</span></label>
              <input id="max_tokens" type="number" class="num" min="64" max="16384" step="64" value="1024">
            </div>
            <div class="s-field">
              <label><span>Режим ответа</span></label>
              <label class="switch-wrap">
                <input id="enable_thinking" type="checkbox" checked onchange="syncThinkBadge()">
                <span>Рассуждения</span>
              </label>
            </div>
          </div>
        </div>
      </div>

      <div id="chat_scroll" class="chat-scroll">
        <div id="messages" class="chat-col">
          <div id="empty_state" class="empty-state">
            <h1 class="empty-title">Локальный инференс готов к работе</h1>
            <p id="empty_desc" class="empty-desc">Выбери окно контекста (16K, 128K или 256K) сверху и нажми «Запустить», чтобы загрузить модель на RTX 2060 SUPER.</p>
            <div class="prompt-chips">
              <button class="chip" onclick="usePrompt('Объясни коротко, как MoE-кэш в VRAM и CPU-share ускоряют локальную генерацию.')">Как работает MoE-кэш?</button>
              <button class="chip" onclick="usePrompt('Напиши на C++20 простой lock-free ring buffer для одного производителя и одного потребителя.')">Ring buffer на C++20</button>
              <button class="chip" onclick="usePrompt('Проверь логику: сколько шагов нужно, чтобы перелить 4 литра ведрами 5 и 3 литра?')">Задача на рассуждение</button>
            </div>
          </div>
        </div>
      </div>

      <div class="composer-wrap">
        <div class="composer">
          <textarea id="chat_input" rows="1" placeholder="Написать сообщение..."></textarea>
          <div class="composer-bar">
            <div class="composer-hint">
              <span>Enter — отправить · Shift+Enter — перенос</span>
            </div>
            <div style="display:flex;gap:6px">
              <button id="btn_abort" class="btn danger" style="display:none" onclick="abortChat()">Остановить</button>
              <button id="btn_send" class="btn primary" onclick="sendMessage()">
                Отправить
                <svg width="13" height="13" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><line x1="22" y1="2" x2="11" y2="13"/><polygon points="22 2 15 22 11 13 2 9 22 2"/></svg>
              </button>
            </div>
          </div>
        </div>
      </div>
    </main>
  </div>
</div>

<script>
let profiles = [];
let selectedKey = '';
let historyMsgs = [];
let abortCtrl = null;
let serverRunning = false;
let serverHealthy = false;
let logsOpen = false;

function levelCls(p){ return p > 88 ? 'bad' : p > 70 ? 'warn' : 'ok'; }
function fmtGiB(mib){ return (mib / 1024).toFixed(2); }
function fmtCtx(c){ return c >= 1024 ? Math.round(c / 1024) + 'K' : String(c); }
function escHtml(s){ return s.replace(/[&<>"']/g, m => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[m])); }

function renderMarkdown(text){
  // Минимальный безопасный рендер: блоки кода ```, inline `code`, **bold**
  const parts = text.split(/(```[\s\S]*?```)/g);
  return parts.map(part => {
    if(part.startsWith('```') && part.endsWith('```')){
      const inner = part.slice(3, -3).replace(/^[a-zA-Z0-9_+-]+\n/, '');
      return `<pre><code>${escHtml(inner)}</code></pre>`;
    }
    let h = escHtml(part);
    h = h.replace(/`([^`\n]+)`/g, '<code>$1</code>');
    h = h.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>');
    return h.split(/\n{2,}/).map(p => `<p>${p.replace(/\n/g, '<br>')}</p>`).join('');
  }).join('');
}

function renderPresets(){
  const grp = document.getElementById('preset_group');
  if(!profiles.length){
    grp.innerHTML = '<span style="padding:4px 10px;font-size:12px;color:var(--fg-3)">Нет профилей</span>';
    return;
  }
  if(!selectedKey) selectedKey = profiles[0].profile_key;
  grp.innerHTML = profiles.map(p => {
    const active = p.profile_key === selectedKey ? 'active' : '';
    return `<button class="seg-btn ${active}" onclick="selectPreset('${p.profile_key}')" title="${p.profile_key}">
      ${fmtCtx(p.context_size)}<small class="num">${Math.round(p.warm_decode_tok_s)}t/s</small>
    </button>`;
  }).join('');
}

function selectPreset(key){
  selectedKey = key;
  renderPresets();
}

function renderMetrics(d){
  document.getElementById('ts').textContent = new Date(d.timestamp_ms).toLocaleTimeString();

  // GPUs
  const gEl = document.getElementById('gpus');
  if(!d.gpus || !d.gpus.length){
    gEl.innerHTML = '<div class="sec-meta">GPU не обнаружены</div>';
  } else {
    gEl.innerHTML = d.gpus.map(g => {
      const vp = g.vram_total_mib ? Math.round(100 * g.vram_used_mib / g.vram_total_mib) : 0;
      return `<div style="margin-bottom:${d.gpus.length > 1 ? '14px' : '0'}">
        <div class="big-row">
          <span style="font-weight:600;font-size:13px">${escHtml(g.name.replace('NVIDIA GeForce ',''))}</span>
          <span class="sec-meta num">${g.temp_c}°C · ${g.power_w}W</span>
        </div>
        <div class="big-row" style="margin-top:4px">
          <span class="big-val num">${fmtGiB(g.vram_used_mib)} <span class="big-unit">/ ${fmtGiB(g.vram_total_mib)} GiB</span></span>
          <span class="sec-meta num">${vp}% VRAM</span>
        </div>
        <div class="meter"><div class="meter-fill ${levelCls(vp)}" style="width:${vp}%"></div></div>
        <div class="stat-list">
          <div class="stat-item"><span class="stat-k">SM / Mem</span><span class="stat-v num">${g.gpu_util_pct}% / ${g.mem_util_pct}%</span></div>
          <div class="stat-item"><span class="stat-k">PCIe</span><span class="stat-v num">Gen${g.pcie_gen} x${g.pcie_width}</span></div>
          <div class="stat-item"><span class="stat-k">PCIe Rx</span><span class="stat-v num">${g.pcie_rx_mbs} MB/s</span></div>
          <div class="stat-item"><span class="stat-k">PCIe Tx</span><span class="stat-v num">${g.pcie_tx_mbs} MB/s</span></div>
        </div>
      </div>`;
    }).join('');
  }

  // RAM & Swap
  const m = d.memory || {};
  const tot = m.ram_total_mib || 1;
  const usedPct = Math.min(100, Math.round(100 * (m.ram_used_mib || 0) / tot));
  const cachePct = Math.min(100 - usedPct, Math.round(100 * (m.ram_cached_mib || 0) / tot));
  document.getElementById('ram_pct').textContent = usedPct + '%';
  document.getElementById('ram_box').innerHTML = `
    <div class="big-row">
      <span class="big-val num">${fmtGiB(m.ram_used_mib || 0)} <span class="big-unit">/ ${fmtGiB(m.ram_total_mib || 0)} GiB</span></span>
      <span class="sec-meta num">своб. ${fmtGiB(m.ram_available_mib || 0)} GiB</span>
    </div>
    <div class="meter" title="Занято + Page Cache">
      <div class="meter-fill ${levelCls(usedPct)}" style="width:${usedPct}%"></div>
      <div class="meter-fill cache" style="width:${cachePct}%"></div>
    </div>
    <div class="stat-list">
      <div class="stat-item"><span class="stat-k">Page Cache</span><span class="stat-v num">${fmtGiB(m.ram_cached_mib || 0)} GiB</span></div>
      <div class="stat-item"><span class="stat-k">Swap</span><span class="stat-v num">${m.swap_used_mib || 0} / ${m.swap_total_mib || 0} MiB</span></div>
    </div>`;

  // CPU
  const shortCpu = (d.cpu.model || 'CPU').replace(' 6-Core Processor','').replace('AMD ','');
  document.getElementById('cpu_title').textContent = shortCpu;
  document.getElementById('cpu_total').textContent = (d.cpu.total_pct || 0) + '%';
  const cores = d.cpu.cores || [];
  const phys = cores.filter(c => c.physical);
  const smt = cores.filter(c => !c.physical);
  const avg = arr => arr.length ? (arr.reduce((a,b) => a + b.usage_pct, 0) / arr.length).toFixed(0) + '%' : '';
  document.getElementById('phys_avg').textContent = avg(phys);
  document.getElementById('cores_phys').innerHTML = phys.map(c => `
    <div class="cpu-col" title="cpu${c.id}: ${c.usage_pct}%">
      <div class="cpu-track"><div class="cpu-bar ${levelCls(c.usage_pct)}" style="height:${Math.max(4, c.usage_pct)}%"></div></div>
      <span class="cpu-lbl num">c${c.id}</span>
    </div>`).join('');
  if(smt.length){
    document.getElementById('smt_wrap').style.display = 'block';
    document.getElementById('smt_avg').textContent = avg(smt);
    document.getElementById('cores_smt').innerHTML = smt.map(c => `
      <div class="cpu-col" title="cpu${c.id} (SMT): ${c.usage_pct}%">
        <div class="cpu-track"><div class="cpu-bar smt" style="height:${Math.max(4, c.usage_pct)}%"></div></div>
        <span class="cpu-lbl num">c${c.id}</span>
      </div>`).join('');
  }

  // Server status
  const s = d.server || {};
  serverRunning = !!s.running;
  document.getElementById('btn_start').style.display = serverRunning ? 'none' : 'inline-flex';
  document.getElementById('btn_stop').style.display = serverRunning ? 'inline-flex' : 'none';
  if(s.profile_key && serverRunning) selectedKey = s.profile_key;
  updateServerBadge(s);
}

function updateServerBadge(s){
  const dot = document.getElementById('srv_dot');
  const lbl = document.getElementById('srv_lbl');
  const emptyDesc = document.getElementById('empty_desc');
  dot.className = 'dot';
  if(!serverRunning){
    serverHealthy = false;
    lbl.textContent = 'Остановлен';
    if(emptyDesc) emptyDesc.textContent = 'Выбери окно контекста (16K, 128K или 256K) сверху и нажми «Запустить», чтобы загрузить модель на RTX 2060 SUPER.';
  } else if(serverHealthy){
    dot.classList.add('ok');
    lbl.textContent = `Готов :${s.port || 8081}`;
    if(emptyDesc) emptyDesc.textContent = 'Модель загружена и готова. Напиши сообщение ниже или выбери быстрый пример.';
  } else {
    dot.classList.add('warn');
    lbl.textContent = 'Загрузка модели...';
    if(emptyDesc) emptyDesc.textContent = 'Идёт загрузка весов и прогрев MoE-кэша (~25 секунд)...';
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
  profiles = await r.json();
  renderPresets();
}

async function startSrv(){
  if(!selectedKey) return;
  serverHealthy = false;
  await fetch('/api/server/start', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({profile_key:selectedKey})});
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
function toggleLogs(){
  logsOpen = !logsOpen;
  document.getElementById('logs').classList.toggle('open', logsOpen);
  document.getElementById('log_arrow').textContent = logsOpen ? 'Скрыть' : 'Показать';
  if(logsOpen) refreshLogs();
}
function toggleSettings(){
  const p = document.getElementById('settings_panel');
  const b = document.getElementById('btn_settings');
  const open = p.classList.toggle('open');
  b.classList.toggle('active', open);
}
function syncThinkBadge(){
  const on = document.getElementById('enable_thinking').checked;
  document.getElementById('think_badge').textContent = 'Thinking: ' + (on ? 'Вкл' : 'Выкл');
}
function usePrompt(txt){
  const inp = document.getElementById('chat_input');
  inp.value = txt;
  inp.focus();
}
function clearChat(){
  historyMsgs = [];
  document.getElementById('messages').innerHTML = `
    <div id="empty_state" class="empty-state">
      <h1 class="empty-title">Новый диалог</h1>
      <p id="empty_desc" class="empty-desc">Контекст очищен. Напиши сообщение ниже.</p>
    </div>`;
}
function abortChat(){
  if(abortCtrl){ abortCtrl.abort(); abortCtrl = null; }
}

async function sendMessage(){
  const inp = document.getElementById('chat_input');
  const text = inp.value.trim();
  if(!text || abortCtrl) return;
  inp.value = '';
  inp.style.height = 'auto';

  const empty = document.getElementById('empty_state');
  if(empty) empty.remove();

  const list = document.getElementById('messages');
  const scroll = document.getElementById('chat_scroll');

  const uRow = document.createElement('div');
  uRow.className = 'msg-row user';
  uRow.innerHTML = `<div class="msg-bubble">${escHtml(text)}</div>`;
  list.appendChild(uRow);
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

  const aRow = document.createElement('div');
  aRow.className = 'msg-row';
  const aWrap = document.createElement('div');
  aWrap.className = 'msg-assistant';

  const thinkEl = document.createElement('details');
  thinkEl.className = 'think-box';
  thinkEl.style.display = 'none';
  thinkEl.open = true;
  thinkEl.innerHTML = '<summary>Рассуждения модели</summary><div class="think-text"></div>';
  const thinkText = thinkEl.querySelector('.think-text');

  const ansEl = document.createElement('div');
  ansEl.innerHTML = '<span style="color:var(--fg-3)">Генерация...</span>';
  const footEl = document.createElement('div');
  footEl.className = 'msg-foot num';

  aWrap.appendChild(thinkEl);
  aWrap.appendChild(ansEl);
  aWrap.appendChild(footEl);
  aRow.appendChild(aWrap);
  list.appendChild(aRow);
  scroll.scrollTop = scroll.scrollHeight;

  document.getElementById('btn_send').style.display = 'none';
  document.getElementById('btn_abort').style.display = 'inline-flex';
  abortCtrl = new AbortController();

  const t0 = performance.now();
  let tFirst = null;
  let fullAns = '';
  let fullThink = '';
  let lastTimings = null;
  let lastUsage = null;

  try{
    const resp = await fetch('/api/chat', {
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify(payload),
      signal:abortCtrl.signal
    });
    if(!resp.ok){
      const errTxt = await resp.text();
      ansEl.innerHTML = `<span style="color:var(--bad)">${escHtml(errTxt || 'Сервер не готов')}</span>`;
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
                thinkEl.style.display = 'block';
                fullThink += delta.reasoning_content;
                thinkText.textContent = fullThink;
              }
              if(delta.content){
                if(tFirst === null) tFirst = performance.now();
                if(fullThink && thinkEl.open) thinkEl.open = false;
                fullAns += delta.content;
                ansEl.innerHTML = renderMarkdown(fullAns);
              }
              scroll.scrollTop = scroll.scrollHeight;
            }
          } catch(_){}
        }
      }
      if(fullAns) historyMsgs.push({role:'assistant', content:fullAns});
      const ttft = tFirst ? ((tFirst - t0) / 1000).toFixed(2) + 's' : '-';
      const pp = lastTimings && lastTimings.prompt_per_second ? lastTimings.prompt_per_second.toFixed(1) + ' t/s' : '-';
      const tg = lastTimings && lastTimings.predicted_per_second ? lastTimings.predicted_per_second.toFixed(1) + ' t/s' : '-';
      const toks = lastUsage ? `${lastUsage.prompt_tokens || 0} in / ${lastUsage.completion_tokens || 0} out` : '';
      footEl.textContent = `TTFT ${ttft} · Prefill ${pp} · Decode ${tg}${toks ? ' · ' + toks : ''}`;
    }
  } catch(e){
    if(e.name === 'AbortError'){
      footEl.textContent = 'Остановлено пользователем';
    } else {
      ansEl.innerHTML = `<span style="color:var(--bad)">Ошибка: ${escHtml(e.message)}</span>`;
    }
  } finally {
    abortCtrl = null;
    document.getElementById('btn_send').style.display = 'inline-flex';
    document.getElementById('btn_abort').style.display = 'none';
  }
}

const chatInput = document.getElementById('chat_input');
chatInput.addEventListener('input', () => {
  chatInput.style.height = 'auto';
  chatInput.style.height = Math.min(160, chatInput.scrollHeight) + 'px';
});
chatInput.addEventListener('keydown', e => {
  if(e.key === 'Enter' && !e.shiftKey){
    e.preventDefault();
    sendMessage();
  }
});

loadProfiles();
const es = new EventSource('/api/stream');
es.onopen = () => { document.getElementById('sse_dot').className = 'dot ok'; };
es.onerror = () => { document.getElementById('sse_dot').className = 'dot bad'; };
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
