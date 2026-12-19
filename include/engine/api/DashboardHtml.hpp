#pragma once

namespace engine::api {

inline constexpr const char* kDashboardHtml = R"HTML(<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Troxl</title>
<link rel="icon" type="image/svg+xml" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 32 32'%3E%3Crect width='32' height='32' rx='8' fill='%23050507'/%3E%3Cpath d='M8 10h16v3.5h-6.2V24h-3.6V13.5H8V10z' fill='%2322c55e'/%3E%3C/svg%3E">
<style>
  :root {
    --bg: #050507;
    --bg-bar: #090a0e;
    --card: #0c0e13;
    --card-2: #11141c;
    --border: #191d26;
    --border-hi: #272d3b;
    --text: #f1f5f9;
    --text-dim: #94a3b8;
    --text-muted: #5a6477;
    --accent: #22c55e;
    --accent-hi: #34d399;
    --accent-bg: rgba(34,197,94,.12);
    --amber: #f59e0b;
    --red: #ef4444;
    --blue: #38bdf8;
    --mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
    --sans: -apple-system, BlinkMacSystemFont, "Inter", "Segoe UI", Roboto, sans-serif;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; }
  html, body { height: 100%; background: var(--bg); color: var(--text); font-family: var(--sans); font-size: 14px; line-height: 1.5; -webkit-font-smoothing: antialiased; }
  body { display: flex; flex-direction: column; overflow: hidden; }

  /* Top Navigation Bar */
  .topbar {
    height: 52px; flex-shrink: 0;
    background: var(--bg-bar); border-bottom: 1px solid var(--border);
    display: flex; align-items: center; justify-content: space-between;
    padding: 0 18px; gap: 14px;
  }
  .top-left, .top-right { display: flex; align-items: center; gap: 12px; }
  .brand { font-weight: 700; font-size: 16px; letter-spacing: -0.02em; color: var(--text); display: flex; align-items: center; gap: 8px; }
  .brand-mark { width: 8px; height: 8px; border-radius: 50%; background: var(--accent); box-shadow: 0 0 10px rgba(34,197,94,.55); }

  .seg {
    display: inline-flex; align-items: center;
    background: #07080b; border: 1px solid var(--border); border-radius: 9px; padding: 3px; gap: 2px;
  }
  .seg-btn {
    border: none; background: transparent; color: var(--text-dim);
    font-family: inherit; font-size: 12.5px; font-weight: 500;
    padding: 5px 11px; border-radius: 6px; cursor: pointer;
    display: inline-flex; align-items: center; gap: 6px; transition: background .15s, color .15s;
  }
  .seg-btn:hover { color: var(--text); }
  .seg-btn.active { background: var(--card-2); color: var(--text); box-shadow: inset 0 0 0 1px var(--border-hi); }
  .seg-btn svg { width: 14px; height: 14px; stroke: currentColor; fill: none; stroke-width: 1.8; }

  .status-pill {
    display: inline-flex; align-items: center; gap: 6px;
    padding: 4px 10px; border-radius: 999px; font-size: 12px; font-weight: 500;
    background: var(--card); border: 1px solid var(--border); color: var(--text-dim);
  }
  .status-dot { width: 7px; height: 7px; border-radius: 50%; background: var(--text-muted); }
  .status-pill.ready .status-dot { background: var(--accent); }
  .status-pill.ready { color: var(--text); }
  .status-pill.gen .status-dot { background: var(--accent-hi); box-shadow: 0 0 8px var(--accent); }
  .status-pill.gen { color: var(--accent-hi); border-color: rgba(34,197,94,.35); }
  .status-pill.loading .status-dot { background: var(--amber); }
  .status-pill.loading { color: var(--amber); }

  .btn {
    border: 1px solid var(--border-hi); background: var(--card); color: var(--text);
    font-family: inherit; font-size: 12.5px; font-weight: 500;
    padding: 5px 12px; border-radius: 8px; cursor: pointer; transition: all .15s;
  }
  .btn:hover { background: var(--card-2); border-color: #384152; }
  .btn.primary { background: var(--accent); border-color: var(--accent); color: #041209; font-weight: 600; }
  .btn.primary:hover { background: var(--accent-hi); }
  .btn.danger { border-color: rgba(239,68,68,.35); color: #fca5a5; }
  .btn.danger:hover { background: rgba(239,68,68,.12); }
  .btn:disabled { opacity: .45; cursor: not-allowed; }

  /* Tab Views */
  .view { display: none; flex: 1; min-height: 0; overflow: hidden; }
  .view.active { display: flex; flex-direction: column; }

  /* ==================== TAB 1: CHAT ==================== */
  .chat-wrap { position: relative; flex: 1; min-height: 0; display: flex; flex-direction: column; }
  .chat-scroll {
    flex: 1; overflow-y: auto; padding: 28px 20px 24px;
    scroll-behavior: auto;
  }
  .chat-scroll::-webkit-scrollbar { width: 6px; }
  .chat-scroll::-webkit-scrollbar-thumb { background: #1e2330; border-radius: 3px; }
  .chat-inner { max-width: 820px; margin: 0 auto; width: 100%; display: flex; flex-direction: column; gap: 20px; min-height: 100%; }

  .empty-state {
    margin: auto; text-align: center; padding: 48px 16px;
  }
  .empty-title { font-size: 30px; font-weight: 700; letter-spacing: -0.03em; margin-bottom: 8px; }
  .empty-sub { font-size: 13px; color: var(--text-dim); }

  .msg-row { display: flex; flex-direction: column; gap: 6px; }
  .msg-row.user { align-items: flex-end; }
  .msg-user {
    max-width: 78%; background: var(--card-2); border: 1px solid var(--border-hi);
    padding: 10px 14px; border-radius: 14px 14px 4px 14px;
    white-space: pre-wrap; word-break: break-word; font-size: 14px;
  }
  .msg-assistant { width: 100%; display: flex; flex-direction: column; gap: 10px; }
  .msg-content { white-space: pre-wrap; word-break: break-word; font-size: 14.5px; line-height: 1.65; color: #e2e8f0; }
  .msg-content pre {
    background: #080a0f; border: 1px solid var(--border); border-radius: 9px;
    padding: 12px 14px; overflow-x: auto; margin: 8px 0; font-family: var(--mono); font-size: 12.5px; line-height: 1.5;
  }
  .msg-content code { font-family: var(--mono); font-size: 12.5px; background: #10131b; padding: 1px 5px; border-radius: 4px; }
  .msg-content pre code { background: transparent; padding: 0; }
  .msg-meta { font-size: 11.5px; font-family: var(--mono); color: var(--text-muted); font-variant-numeric: tabular-nums; }

  /* Thinking Box */
  .think-box {
    background: #08090d; border: 1px solid var(--border); border-radius: 10px; overflow: hidden;
  }
  .think-box summary {
    padding: 8px 12px; cursor: pointer; font-size: 12px; color: var(--text-dim);
    display: flex; align-items: center; justify-content: space-between; user-select: none; list-style: none;
  }
  .think-box summary::-webkit-details-marker { display: none; }
  .think-box summary:hover { color: var(--text); }
  .think-body {
    padding: 10px 12px; border-top: 1px solid var(--border);
    font-size: 12.5px; color: var(--text-dim); white-space: pre-wrap; word-break: break-word;
    max-height: 320px; overflow-y: auto; line-height: 1.55;
  }

  /* Tool Call Card */
  .tool-card {
    background: #080a0f; border: 1px solid var(--border-hi); border-radius: 10px; overflow: hidden;
  }
  .tool-card summary {
    padding: 8px 12px; cursor: pointer; font-size: 12px; font-family: var(--mono);
    display: flex; align-items: center; justify-content: space-between; gap: 10px;
    user-select: none; list-style: none;
  }
  .tool-card summary::-webkit-details-marker { display: none; }
  .tool-left { display: flex; align-items: center; gap: 8px; color: var(--text); }
  .tool-lang { color: var(--blue); background: rgba(56,189,248,.12); padding: 1px 6px; border-radius: 4px; font-size: 11px; }
  .tool-badge { font-size: 11px; padding: 2px 7px; border-radius: 999px; font-weight: 600; }
  .tool-badge.run { color: var(--amber); background: rgba(245,158,11,.14); }
  .tool-badge.ok { color: var(--accent-hi); background: var(--accent-bg); }
  .tool-badge.err { color: #fca5a5; background: rgba(239,68,68,.15); }
  .tool-body {
    border-top: 1px solid var(--border); padding: 10px 12px; display: flex; flex-direction: column; gap: 8px;
  }
  .tool-pre {
    background: #050609; border: 1px solid var(--border); border-radius: 6px;
    padding: 8px 10px; font-family: var(--mono); font-size: 11.5px; color: var(--text-dim);
    white-space: pre-wrap; word-break: break-word; max-height: 220px; overflow-y: auto;
  }
  .tool-out-label { font-size: 11px; color: var(--text-muted); text-transform: uppercase; letter-spacing: .04em; }

  /* Floating Scroll-to-Bottom Button */
  .scroll-down-btn {
    position: absolute; right: 24px; bottom: 136px; z-index: 20;
    display: none; align-items: center; gap: 6px;
    background: var(--card-2); border: 1px solid var(--border-hi); color: var(--text);
    padding: 6px 12px; border-radius: 999px; font-size: 12px; cursor: pointer;
    box-shadow: 0 6px 20px rgba(0,0,0,.6);
  }
  .scroll-down-btn.show { display: inline-flex; }
  .scroll-down-btn:hover { border-color: var(--accent); color: var(--accent-hi); }

  /* Composer */
  .composer-outer { flex-shrink: 0; padding: 10px 20px 18px; background: var(--bg); }
  .composer {
    max-width: 820px; margin: 0 auto;
    background: var(--bg-bar); border: 1px solid var(--border-hi); border-radius: 14px;
    padding: 10px 12px 8px; display: flex; flex-direction: column; gap: 8px;
    transition: border-color .15s;
  }
  .composer:focus-within { border-color: #3a4459; }
  .composer textarea {
    width: 100%; background: transparent; border: none; outline: none; resize: none;
    color: var(--text); font-family: inherit; font-size: 14px; line-height: 1.5;
    min-height: 40px; max-height: 180px;
  }
  .composer textarea::placeholder { color: var(--text-muted); }
  .composer-bar {
    display: flex; align-items: center; justify-content: space-between; gap: 8px; flex-wrap: wrap;
    padding-top: 4px; border-top: 1px solid #13161e;
  }
  .composer-controls { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
  .ctl-group {
    display: inline-flex; align-items: center; gap: 2px;
    background: #06070a; border: 1px solid var(--border); border-radius: 7px; padding: 2px;
  }
  .ctl-label { font-size: 11px; color: var(--text-muted); padding: 0 6px; user-select: none; }
  .ctl-btn {
    border: none; background: transparent; color: var(--text-dim);
    font-family: inherit; font-size: 11.5px; padding: 3px 7px; border-radius: 5px; cursor: pointer;
  }
  .ctl-btn:hover { color: var(--text); }
  .ctl-btn.active { background: var(--card-2); color: var(--accent-hi); }
  .ctl-select {
    background: #06070a; color: var(--text); border: 1px solid var(--border);
    border-radius: 7px; padding: 4px 7px; font-size: 11.5px; font-family: var(--mono); outline: none; cursor: pointer;
  }
  .ctl-toggle {
    border: 1px solid var(--border); background: #06070a; color: var(--text-dim);
    border-radius: 7px; padding: 4px 8px; font-size: 11.5px; cursor: pointer;
    display: inline-flex; align-items: center; gap: 5px;
  }
  .ctl-toggle.on { border-color: rgba(34,197,94,.4); color: var(--accent-hi); background: var(--accent-bg); }

  .composer-right { display: flex; align-items: center; gap: 10px; }
  .ctx-mini {
    display: flex; flex-direction: column; align-items: flex-end; gap: 3px;
    font-family: var(--mono); font-size: 11px; color: var(--text-dim); font-variant-numeric: tabular-nums;
  }
  .ctx-mini-bar { width: 92px; height: 4px; background: #141821; border-radius: 2px; overflow: hidden; }
  .ctx-mini-fill { height: 100%; width: 0%; background: var(--accent); transition: width .25s; }
  .icon-btn {
    width: 30px; height: 30px; border-radius: 8px; border: 1px solid var(--border);
    background: transparent; color: var(--text-dim); cursor: pointer;
    display: inline-flex; align-items: center; justify-content: center;
  }
  .icon-btn:hover { color: var(--text); background: var(--card-2); }
  .send-btn {
    width: 34px; height: 34px; border-radius: 9px; border: none;
    background: var(--accent); color: #041209; cursor: pointer;
    display: inline-flex; align-items: center; justify-content: center; transition: background .15s;
  }
  .send-btn:hover { background: var(--accent-hi); }
  .send-btn.stop { background: var(--red); color: #fff; }

  /* ==================== TAB 2: MONITOR ==================== */
  .mon-scroll { flex: 1; overflow-y: auto; padding: 18px 22px 28px; }
  .mon-inner { max-width: 1360px; margin: 0 auto; display: flex; flex-direction: column; gap: 14px; }

  .state-strip {
    background: var(--card); border: 1px solid var(--border); border-radius: 12px;
    padding: 12px 16px; display: flex; align-items: center; justify-content: space-between; gap: 12px; flex-wrap: wrap;
  }
  .state-left { display: flex; align-items: center; gap: 14px; flex-wrap: wrap; }
  .state-title { font-weight: 600; font-size: 13px; }
  .state-dots { display: flex; align-items: center; gap: 12px; font-size: 12px; color: var(--text-muted); }
  .state-dots span.on { color: var(--accent-hi); font-weight: 600; }

  .card-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(210px, 1fr)); gap: 12px; }
  .mcard {
    background: var(--card); border: 1px solid var(--border); border-radius: 12px;
    padding: 14px 16px; display: flex; flex-direction: column; justify-content: space-between; gap: 10px;
    min-height: 128px;
  }
  .mcard-head { font-size: 12px; color: var(--text-dim); display: flex; align-items: center; justify-content: space-between; }
  .mcard-val { font-size: 24px; font-weight: 700; font-family: var(--mono); letter-spacing: -0.02em; font-variant-numeric: tabular-nums; }
  .mcard-val small { font-size: 13px; font-weight: 500; color: var(--text-dim); }
  .mcard-sub { font-size: 11.5px; color: var(--text-dim); font-family: var(--mono); font-variant-numeric: tabular-nums; }
  .spark { width: 100%; height: 28px; display: block; }
  .bar-track { width: 100%; height: 6px; background: #141821; border-radius: 3px; overflow: hidden; }
  .bar-fill { height: 100%; background: var(--accent); border-radius: 3px; transition: width .25s; }
  .bar-fill.amber { background: var(--amber); }
  .bar-fill.blue { background: var(--blue); }

  .cpu-cores-grid { display: grid; grid-template-columns: repeat(6, 1fr); gap: 4px; margin-top: 4px; }
  .core-cell { display: flex; flex-direction: column; gap: 2px; }
  .core-bar { height: 18px; background: #12161f; border-radius: 3px; display: flex; align-items: flex-end; overflow: hidden; }
  .core-bar-in { width: 100%; background: var(--accent); transition: height .25s; }
  .core-bar-in.smt { background: #334155; }
  .core-lbl { font-size: 9.5px; text-align: center; font-family: var(--mono); color: var(--text-muted); }

  .mon-bottom { display: grid; grid-template-columns: 320px 1fr; gap: 12px; }
  @media (max-width: 900px) { .mon-bottom { grid-template-columns: 1fr; } }

  .donut-wrap { display: flex; flex-direction: column; align-items: center; gap: 14px; padding: 6px 0; }
  .kv-row { display: flex; justify-content: space-between; font-size: 12px; color: var(--text-dim); font-family: var(--mono); width: 100%; }
  .kv-row b { color: var(--text); font-weight: 500; }

  .req-table { width: 100%; border-collapse: collapse; font-size: 12px; font-family: var(--mono); font-variant-numeric: tabular-nums; }
  .req-table th { text-align: left; color: var(--text-muted); font-weight: 500; padding: 6px 8px; border-bottom: 1px solid var(--border); font-size: 11px; }
  .req-table td { padding: 7px 8px; border-bottom: 1px solid #12151d; color: var(--text-dim); }
  .req-table td.hi { color: var(--text); }

  .log-box {
    margin-top: 10px; background: #06070a; border: 1px solid var(--border); border-radius: 8px;
    padding: 10px 12px; font-family: var(--mono); font-size: 11px; color: var(--text-dim);
    white-space: pre-wrap; max-height: 220px; overflow-y: auto; display: none;
  }
  .log-box.open { display: block; }

  /* ==================== TAB 3: ABOUT ==================== */
  .about-scroll { flex: 1; overflow-y: auto; padding: 24px 20px; }
  .about-inner { max-width: 760px; margin: 0 auto; display: flex; flex-direction: column; gap: 14px; }
  .acard { background: var(--card); border: 1px solid var(--border); border-radius: 12px; padding: 18px 20px; }
  .acard h3 { font-size: 14px; font-weight: 600; margin-bottom: 12px; color: var(--text); }
  .arow { display: grid; grid-template-columns: 170px 1fr; gap: 12px; padding: 6px 0; font-size: 13px; border-bottom: 1px solid #12151d; }
  .arow:last-child { border-bottom: none; }
  .arow .k { color: var(--text-dim); }
  .arow .v { color: var(--text); font-family: var(--mono); font-size: 12.5px; display: flex; align-items: center; gap: 8px; }
  .copy-btn {
    border: 1px solid var(--border-hi); background: transparent; color: var(--text-dim);
    border-radius: 5px; padding: 2px 7px; font-size: 11px; cursor: pointer;
  }
  .copy-btn:hover { color: var(--text); border-color: var(--accent); }
</style>
</head>
<body>

<header class="topbar">
  <div class="top-left">
    <div class="brand"><span class="brand-mark"></span>Troxl</div>
    <div class="seg" role="tablist">
      <button class="seg-btn active" data-tab="chat" onclick="switchTab('chat')">
        <svg viewBox="0 0 24 24"><path d="M21 15a2 2 0 0 1-2 2H7l-4 4V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2z"/></svg>
        Chat
      </button>
      <button class="seg-btn" data-tab="monitor" onclick="switchTab('monitor')">
        <svg viewBox="0 0 24 24"><polyline points="22 12 18 12 15 21 9 3 6 12 2 12"/></svg>
        Monitor
      </button>
      <button class="seg-btn" data-tab="about" onclick="switchTab('about')">
        <svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="10"/><line x1="12" y1="16" x2="12" y2="12"/><line x1="12" y1="8" x2="12.01" y2="8"/></svg>
        About
      </button>
    </div>
  </div>
  <div class="top-right">
    <div class="seg" id="preset_seg"></div>
    <div class="status-pill" id="srv_pill"><span class="status-dot"></span><span id="srv_txt">Offline</span></div>
    <button class="btn primary" id="srv_btn" onclick="toggleServer()">Запустить</button>
  </div>
</header>

<!-- ==================== CHAT VIEW ==================== -->
<section id="view_chat" class="view active">
  <div class="chat-wrap">
    <div id="chat_scroll" class="chat-scroll">
      <div id="messages" class="chat-inner">
        <div id="empty_state" class="empty-state">
          <h1 class="empty-title">Ask anything</h1>
          <p id="empty_sub" class="empty-sub">Локальный инференс на этом ПК. Данные никуда не отправляются.</p>
        </div>
      </div>
    </div>

    <button id="scroll_down_btn" class="scroll-down-btn" onclick="scrollToBottom(true)">↓ Вниз</button>

    <div class="composer-outer">
      <div class="composer">
        <textarea id="chat_input" rows="1" placeholder="Напиши задачу или вопрос..." onkeydown="onInputKey(event)" oninput="autoResize(this)"></textarea>
        <div class="composer-bar">
          <div class="composer-controls">
            <div class="ctl-group" title="Режим размышлений Qwen4">
              <span class="ctl-label">Думать</span>
              <button class="ctl-btn" data-think="off" onclick="setThink('off')">Выкл</button>
              <button class="ctl-btn" data-think="low" onclick="setThink('low')">Низк</button>
              <button class="ctl-btn active" data-think="medium" onclick="setThink('medium')">Сред</button>
              <button class="ctl-btn" data-think="high" onclick="setThink('high')">Выс</button>
            </div>

            <select id="think_budget" class="ctl-select" title="Лимит токенов на размышление">
              <option value="-1">Бюджет: ∞</option>
              <option value="512">Бюджет: 512</option>
              <option value="1024">Бюджет: 1K</option>
              <option value="2048">Бюджет: 2K</option>
              <option value="4096">Бюджет: 4K</option>
              <option value="8192">Бюджет: 8K</option>
            </select>

            <button id="tools_btn" class="ctl-toggle on" onclick="toggleTools()" title="Разрешить модели проверять компиляцию и синтаксис кода">
              Проверка кода: Вкл
            </button>
          </div>

          <div class="composer-right">
            <div class="ctx-mini" id="ctx_mini" title="Заполненность контекста диалога">
              <span id="ctx_mini_txt">0 / 16K tok (0%)</span>
              <div class="ctx-mini-bar"><div id="ctx_mini_fill" class="ctx-mini-fill"></div></div>
            </div>
            <button class="icon-btn" onclick="clearChat()" title="Очистить диалог">
              <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><polyline points="3 6 5 6 21 6"/><path d="M19 6l-1 14H6L5 6"/><path d="M10 11v6M14 11v6"/></svg>
            </button>
            <button id="send_btn" class="send-btn" onclick="onSendOrStop()" title="Отправить (Enter)">
              <svg id="send_ico" width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2"><line x1="22" y1="2" x2="11" y2="13"/><polygon points="22 2 15 22 11 13 2 9 22 2"/></svg>
            </button>
          </div>
        </div>
      </div>
    </div>
  </div>
</section>

<!-- ==================== MONITOR VIEW ==================== -->
<section id="view_monitor" class="view">
  <div class="mon-scroll">
    <div class="mon-inner">
      <div class="state-strip">
        <div class="state-left">
          <span class="state-title">Model state</span>
          <div class="state-dots">
            <span id="st_idle">● Idle</span>
            <span id="st_loading">● Loading</span>
            <span id="st_gen">● Generating</span>
            <span id="st_off">● Offline</span>
          </div>
        </div>
        <div class="mcard-sub" id="mon_sub_right">Ожидание запуска профиля</div>
      </div>

      <div class="card-grid" id="mon_cards">
        <div class="mcard">
          <div class="mcard-head"><span>Model</span><span id="m_ctx_tag">—</span></div>
          <div class="mcard-val" style="font-size:15px;line-height:1.3" id="m_name">Не загружена</div>
          <div class="mcard-sub" id="m_cache_info">MoE cache: —</div>
        </div>

        <div class="mcard">
          <div class="mcard-head"><span>Speed</span><span id="m_prefill_val">—</span></div>
          <div class="mcard-val" id="m_decode_val">— <small>t/s</small></div>
          <svg class="spark" id="sp_speed" viewBox="0 0 120 28" preserveAspectRatio="none"></svg>
        </div>

        <div class="mcard">
          <div class="mcard-head"><span>CPU</span><span id="m_cpu_cores">—</span></div>
          <div class="mcard-val" id="m_cpu_val">0 <small>%</small></div>
          <div class="cpu-cores-grid" id="cpu_cores_grid"></div>
        </div>

        <div class="mcard">
          <div class="mcard-head"><span>System RAM</span><span id="m_ram_cache">Cache: —</span></div>
          <div class="mcard-val" id="m_ram_val">— <small>GB</small></div>
          <div class="bar-track"><div class="bar-fill" id="m_ram_bar"></div></div>
          <div class="mcard-sub" id="m_ram_sub">Free: —</div>
        </div>
      </div>

      <!-- Dynamic GPU Cards (1 or 2 GPUs) -->
      <div class="card-grid" id="gpu_cards"></div>

      <div class="mon-bottom">
        <div class="mcard">
          <div class="mcard-head"><span>Context fill</span><span id="donut_ctx_max">—</span></div>
          <div class="donut-wrap">
            <svg width="116" height="116" viewBox="0 0 116 116">
              <circle cx="58" cy="58" r="46" fill="none" stroke="#141821" stroke-width="10"/>
              <circle id="donut_arc" cx="58" cy="58" r="46" fill="none" stroke="#22c55e" stroke-width="10"
                stroke-linecap="round" stroke-dasharray="289" stroke-dashoffset="289" transform="rotate(-90 58 58)"/>
              <text id="donut_pct" x="58" y="55" text-anchor="middle" fill="#f1f5f9" font-size="18" font-weight="700" font-family="ui-monospace,monospace">0%</text>
              <text id="donut_sub" x="58" y="72" text-anchor="middle" fill="#64748b" font-size="10.5" font-family="ui-monospace,monospace">0 / 16K</text>
            </svg>
            <div class="kv-row"><span>Prompt tokens</span><b id="kv_prompt">0</b></div>
            <div class="kv-row"><span>Output tokens</span><b id="kv_output">0</b></div>
            <div class="kv-row"><span>Free context</span><b id="kv_free">0</b></div>
            <div class="kv-row"><span>MoE cache VRAM</span><b id="kv_moe">—</b></div>
          </div>
        </div>

        <div class="mcard" style="justify-content:flex-start;">
          <div class="mcard-head">
            <span>Recent requests</span>
            <button class="copy-btn" onclick="toggleLogs()">Логи llama-server</button>
          </div>
          <div style="overflow-x:auto;">
            <table class="req-table">
              <thead>
                <tr><th>TIME</th><th>STATUS</th><th>PROMPT</th><th>OUTPUT</th><th>PREFILL</th><th>DECODE</th><th>TOOLS</th><th>DUR</th></tr>
              </thead>
              <tbody id="req_tbody">
                <tr><td colspan="8" style="color:var(--text-muted);text-align:center;padding:18px;">Пока нет запросов в этой сессии</td></tr>
              </tbody>
            </table>
          </div>
          <pre id="log_box" class="log-box"></pre>
        </div>
      </div>
    </div>
  </div>
</section>

<!-- ==================== ABOUT VIEW ==================== -->
<section id="view_about" class="view">
  <div class="about-scroll">
    <div class="about-inner">
      <div class="acard">
        <h3>Model and engine</h3>
        <div class="arow"><span class="k">Model</span><span class="v" id="ab_model">—</span></div>
        <div class="arow"><span class="k">Engine</span><span class="v">Troxl v0.6 (llama.cpp + expert-profile)</span></div>
        <div class="arow"><span class="k">Context</span><span class="v" id="ab_ctx">—</span></div>
        <div class="arow"><span class="k">KV cache</span><span class="v" id="ab_kv">—</span></div>
        <div class="arow"><span class="k">MoE cache</span><span class="v" id="ab_moe">—</span></div>
      </div>

      <div class="acard">
        <h3>This PC</h3>
        <div class="arow"><span class="k">GPU</span><span class="v" id="ab_gpu">—</span></div>
        <div class="arow"><span class="k">CPU</span><span class="v" id="ab_cpu">—</span></div>
        <div class="arow"><span class="k">RAM</span><span class="v" id="ab_ram">—</span></div>
      </div>

      <div class="acard">
        <h3>Connect your tools</h3>
        <div class="arow">
          <span class="k">OpenAI base URL</span>
          <span class="v"><span id="ab_url">—</span> <button class="copy-btn" onclick="copyText('ab_url')">Copy</button></span>
        </div>
        <div class="arow">
          <span class="k">Code verifier API</span>
          <span class="v"><span id="ab_tool_url">—</span> <button class="copy-btn" onclick="copyText('ab_tool_url')">Copy</button></span>
        </div>
      </div>
    </div>
  </div>
</section>

<script>
const CODE_TOOL_SCHEMA = [{
  type: "function",
  function: {
    name: "check_code",
    description: "Check syntax and compilation of code without executing it. Supports javascript, typescript, python, cpp, c, bash, rust, go, json, html. Always call this tool to verify non-trivial code before presenting the final answer.",
    parameters: {
      type: "object",
      properties: {
        language: {
          type: "string",
          enum: ["javascript", "typescript", "python", "cpp", "c", "bash", "rust", "go", "json", "html"],
          description: "Programming language of the code"
        },
        code: {
          type: "string",
          description: "Complete source code to check for syntax/compile errors"
        }
      },
      required: ["language", "code"]
    }
  }
}];

let profiles = [];
let selectedProfile = "";
let serverState = { running: false, ready: false, generating: false, moe_cache_mib: 0, context_size: 16384 };
let thinkMode = "medium";
let toolsEnabled = true;
let historyMsgs = [];
let abortCtrl = null;
let autoScroll = true;
let ctxUsage = { prompt: 0, output: 0, total: 0 };
let recentReqs = [];
let speedHist = [];
let gpuHist = {};
let logsOpen = false;

function escHtml(s) {
  return String(s).replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;").replace(/"/g,"&quot;");
}
function fmtNum(n) { return Math.round(n || 0).toLocaleString("ru-RU"); }
function fmtCtx(n) {
  if (!n) return "16K";
  return n >= 1024 ? Math.round(n / 1024) + "K" : String(n);
}

function switchTab(tab) {
  document.querySelectorAll(".seg-btn[data-tab]").forEach(b => b.classList.toggle("active", b.dataset.tab === tab));
  document.querySelectorAll(".view").forEach(v => v.classList.toggle("active", v.id === "view_" + tab));
}

function setThink(mode) {
  thinkMode = mode;
  document.querySelectorAll(".ctl-btn[data-think]").forEach(b => b.classList.toggle("active", b.dataset.think === mode));
  const bud = document.getElementById("think_budget");
  bud.disabled = (mode === "off");
  bud.style.opacity = mode === "off" ? "0.4" : "1";
}

function toggleTools() {
  toolsEnabled = !toolsEnabled;
  const btn = document.getElementById("tools_btn");
  btn.classList.toggle("on", toolsEnabled);
  btn.textContent = toolsEnabled ? "Проверка кода: Вкл" : "Проверка кода: Выкл";
}

function autoResize(el) {
  el.style.height = "auto";
  el.style.height = Math.min(el.scrollHeight, 180) + "px";
}

// Smart Auto-Scroll: never lock user if they scrolled up!
const chatScrollEl = document.getElementById("chat_scroll");
const scrollDownBtn = document.getElementById("scroll_down_btn");
chatScrollEl.addEventListener("scroll", () => {
  const dist = chatScrollEl.scrollHeight - chatScrollEl.scrollTop - chatScrollEl.clientHeight;
  autoScroll = dist < 80;
  scrollDownBtn.classList.toggle("show", !autoScroll);
});
function scrollToBottom(force = false) {
  if (force) { autoScroll = true; scrollDownBtn.classList.remove("show"); }
  if (autoScroll) { chatScrollEl.scrollTop = chatScrollEl.scrollHeight; }
}

function updateContextUI() {
  const maxCtx = serverState.context_size || 16384;
  const used = ctxUsage.total || (ctxUsage.prompt + ctxUsage.output);
  const pct = Math.min(100, (used / maxCtx) * 100);
  const color = pct > 90 ? "var(--red)" : pct > 70 ? "var(--amber)" : "var(--accent)";

  document.getElementById("ctx_mini_txt").textContent = `${fmtNum(used)} / ${fmtCtx(maxCtx)} tok (${pct.toFixed(1)}%)`;
  const fill = document.getElementById("ctx_mini_fill");
  fill.style.width = pct.toFixed(1) + "%";
  fill.style.background = color;

  // Monitor donut
  const circ = 289;
  const arc = document.getElementById("donut_arc");
  arc.style.strokeDashoffset = (circ * (1 - pct / 100)).toFixed(1);
  arc.style.stroke = color;
  document.getElementById("donut_pct").textContent = Math.round(pct) + "%";
  document.getElementById("donut_sub").textContent = `${fmtNum(used)} / ${fmtCtx(maxCtx)}`;
  document.getElementById("donut_ctx_max").textContent = fmtCtx(maxCtx);
  document.getElementById("kv_prompt").textContent = fmtNum(ctxUsage.prompt);
  document.getElementById("kv_output").textContent = fmtNum(ctxUsage.output);
  document.getElementById("kv_free").textContent = fmtNum(Math.max(0, maxCtx - used));
}

function renderSparkline(svgId, arr, maxVal, color) {
  const el = document.getElementById(svgId);
  if (!el || arr.length < 2) return;
  const w = 120, h = 28;
  const hi = Math.max(maxVal || 1, ...arr, 1);
  const pts = arr.map((v, i) => {
    const x = (i / (arr.length - 1)) * w;
    const y = h - 2 - (Math.min(v, hi) / hi) * (h - 5);
    return `${x.toFixed(1)},${y.toFixed(1)}`;
  }).join(" ");
  el.innerHTML = `<polyline fill="none" stroke="${color}" stroke-width="1.6" points="${pts}"/>`;
}

async function loadProfiles() {
  try {
    const r = await fetch("/api/profiles");
    profiles = await r.json();
    const seg = document.getElementById("preset_seg");
    seg.innerHTML = "";
    profiles.forEach(p => {
      const b = document.createElement("button");
      b.className = "seg-btn";
      b.textContent = fmtCtx(p.context_size);
      b.dataset.key = p.profile_key;
      b.onclick = () => selectProfile(p.profile_key);
      seg.appendChild(b);
    });
    if (profiles.length && !selectedProfile) {
      selectProfile(profiles[0].profile_key);
    }
  } catch (e) {}
}

function selectProfile(key) {
  selectedProfile = key;
  document.querySelectorAll("#preset_seg .seg-btn").forEach(b => b.classList.toggle("active", b.dataset.key === key));
  const p = profiles.find(x => x.profile_key === key);
  if (p) {
    serverState.context_size = p.context_size;
    updateContextUI();
  }
}

async function toggleServer() {
  const btn = document.getElementById("srv_btn");
  btn.disabled = true;
  try {
    if (serverState.running) {
      await fetch("/api/server/stop", { method: "POST" });
    } else if (selectedProfile) {
      await fetch("/api/server/start", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ profile_key: selectedProfile })
      });
    }
  } finally {
    btn.disabled = false;
  }
}

function updateServerControls(srv) {
  serverState.running = !!srv.running;
  serverState.moe_cache_mib = srv.moe_cache_mib || 0;
  if (srv.profile_key) {
    selectedProfile = srv.profile_key;
    document.querySelectorAll("#preset_seg .seg-btn").forEach(b => b.classList.toggle("active", b.dataset.key === selectedProfile));
    const p = profiles.find(x => x.profile_key === selectedProfile);
    if (p) {
      serverState.context_size = p.context_size;
      document.getElementById("ab_kv").textContent = `${p.cache_type_k || "q8_0"} / ${p.cache_type_v || "q8_0"}`;
    }
  }
  const pill = document.getElementById("srv_pill");
  const txt = document.getElementById("srv_txt");
  const btn = document.getElementById("srv_btn");

  pill.className = "status-pill";
  let stId = "st_off";
  if (!srv.running) {
    txt.textContent = "Offline";
    btn.textContent = "Запустить";
    btn.className = "btn primary";
    serverState.ready = false;
  } else if (serverState.generating) {
    pill.classList.add("gen");
    txt.textContent = "Generating";
    btn.textContent = "Unload";
    btn.className = "btn danger";
    stId = "st_gen";
  } else if (serverState.ready) {
    pill.classList.add("ready");
    txt.textContent = "Idle";
    btn.textContent = "Unload";
    btn.className = "btn danger";
    stId = "st_idle";
  } else {
    pill.classList.add("loading");
    txt.textContent = "Loading...";
    btn.textContent = "Stop";
    btn.className = "btn danger";
    stId = "st_loading";
  }
  ["st_idle","st_loading","st_gen","st_off"].forEach(id => document.getElementById(id).classList.toggle("on", id === stId));

  const modelBase = srv.model_path ? srv.model_path.split("/").pop().replace(/-00001-of-\d+\.gguf$/,"") : "Не загружена";
  document.getElementById("m_name").textContent = modelBase;
  document.getElementById("m_ctx_tag").textContent = fmtCtx(serverState.context_size);
  const moeTxt = serverState.moe_cache_mib > 0 ? `${serverState.moe_cache_mib} MiB` : "auto";
  document.getElementById("m_cache_info").textContent = `MoE cache: ${moeTxt}` + (srv.expert_profile_ready ? " · warm-start" : "");
  document.getElementById("kv_moe").textContent = moeTxt;
  document.getElementById("mon_sub_right").textContent = srv.running ? `PID ${srv.pid} · :${srv.port} · ${fmtCtx(serverState.context_size)}` : "Сервер остановлен";

  document.getElementById("ab_model").textContent = modelBase;
  document.getElementById("ab_ctx").textContent = `${fmtNum(serverState.context_size)} tokens`;
  document.getElementById("ab_moe").textContent = `${moeTxt}` + (srv.expert_profile_ready ? " (expert-profile active)" : "");
  const host = location.hostname || "127.0.0.1";
  document.getElementById("ab_url").textContent = `http://${host}:${srv.port || 8081}/v1`;
  document.getElementById("ab_tool_url").textContent = `${location.origin}/api/tools/check_code`;
  if (srv.running) {
    document.getElementById("empty_sub").textContent = `${modelBase} · ${fmtCtx(serverState.context_size)} · локально на этом ПК`;
  }
}

async function pollHealth() {
  if (!serverState.running) { serverState.ready = false; return; }
  try {
    const r = await fetch("/api/server/health");
    serverState.ready = (r.status === 200);
  } catch { serverState.ready = false; }
}
setInterval(pollHealth, 2000);

function renderMetrics(m) {
  if (m.server) updateServerControls(m.server);

  // CPU
  const cpuPct = m.cpu ? Math.round(m.cpu.total_percent || 0) : 0;
  document.getElementById("m_cpu_val").innerHTML = `${cpuPct} <small>%</small>`;
  const cores = (m.cpu && m.cpu.per_core_percent) ? m.cpu.per_core_percent : [];
  document.getElementById("m_cpu_cores").textContent = `${cores.length} threads`;
  const grid = document.getElementById("cpu_cores_grid");
  if (cores.length) {
    if (grid.children.length !== cores.length) {
      grid.innerHTML = cores.map((_, i) =>
        `<div class="core-cell"><div class="core-bar"><div class="core-bar-in ${i >= cores.length/2 ? "smt" : ""}" id="cb_${i}"></div></div><div class="core-lbl">${i}</div></div>`
      ).join("");
    }
    cores.forEach((v, i) => {
      const el = document.getElementById("cb_" + i);
      if (el) el.style.height = Math.max(4, Math.min(100, Math.round(v))) + "%";
    });
  }

  // RAM
  if (m.memory) {
    const usedGb = (m.memory.ram_used_mib || 0) / 1024;
    const totGb = (m.memory.ram_total_mib || 1) / 1024;
    const cacheGb = (m.memory.ram_cached_mib || 0) / 1024;
    const freeGb = (m.memory.ram_available_mib || 0) / 1024;
    document.getElementById("m_ram_val").innerHTML = `${usedGb.toFixed(1)} <small>/ ${totGb.toFixed(1)} GB</small>`;
    document.getElementById("m_ram_cache").textContent = `Cache: ${cacheGb.toFixed(1)} GB`;
    document.getElementById("m_ram_bar").style.width = Math.min(100, (usedGb / totGb) * 100).toFixed(1) + "%";
    document.getElementById("m_ram_sub").textContent = `Available: ${freeGb.toFixed(1)} GB`;
    document.getElementById("ab_ram").textContent = `${totGb.toFixed(1)} GB DDR5`;
  }
  document.getElementById("ab_cpu").textContent = m.cpu ? `${cores.length} threads (${Math.floor(cores.length/2)} physical)` : "—";

  // GPUs (supports 1 or 2+ GPUs seamlessly)
  const gpus = m.gpus || [];
  const gWrap = document.getElementById("gpu_cards");
  if (gpus.length) {
    document.getElementById("ab_gpu").textContent = gpus.map(g => `${g.name} (${(g.vram_total_mib/1024).toFixed(0)} GB, PCIe Gen${g.pcie_gen} x${g.pcie_width})`).join(" + ");
    if (gWrap.dataset.count !== String(gpus.length)) {
      gWrap.dataset.count = String(gpus.length);
      gWrap.innerHTML = gpus.map((g, i) => `
        <div class="mcard">
          <div class="mcard-head"><span>GPU ${i} Load</span><span>${escHtml(g.name.replace("NVIDIA GeForce ",""))}</span></div>
          <div class="mcard-val" id="g_util_${i}">0 <small>%</small></div>
          <svg class="spark" id="sp_gutil_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg>
        </div>
        <div class="mcard">
          <div class="mcard-head"><span>GPU ${i} VRAM</span><span id="g_vram_pct_${i}">0%</span></div>
          <div class="mcard-val" id="g_vram_${i}">0 <small>GB</small></div>
          <div class="bar-track"><div class="bar-fill" id="g_vbar_${i}"></div></div>
          <div class="mcard-sub" id="g_vsub_${i}">Free: —</div>
        </div>
        <div class="mcard">
          <div class="mcard-head"><span>GPU ${i} Temp & Power</span><span id="g_pwr_${i}">— W</span></div>
          <div class="mcard-val" id="g_temp_${i}">— <small>°C</small></div>
          <svg class="spark" id="sp_gtemp_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg>
        </div>
        <div class="mcard">
          <div class="mcard-head"><span>GPU ${i} PCIe</span><span>Gen${g.pcie_gen} x${g.pcie_width}</span></div>
          <div class="mcard-val" id="g_pcie_${i}">0.0 <small>MB/s</small></div>
          <svg class="spark" id="sp_gpcie_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg>
          <div class="mcard-sub" id="g_pcie_sub_${i}">TX 0 · RX 0 MB/s</div>
        </div>
      `).join("");
    }
    gpus.forEach((g, i) => {
      if (!gpuHist[i]) gpuHist[i] = { u: [], t: [], p: [] };
      const u = g.gpu_util_percent || 0;
      const t = g.temperature_c || 0;
      const tx = (g.pcie_tx_kbps || 0) / 1024;
      const rx = (g.pcie_rx_kbps || 0) / 1024;
      const pcieTot = tx + rx;
      gpuHist[i].u.push(u); if (gpuHist[i].u.length > 45) gpuHist[i].u.shift();
      gpuHist[i].t.push(t); if (gpuHist[i].t.length > 45) gpuHist[i].t.shift();
      gpuHist[i].p.push(pcieTot); if (gpuHist[i].p.length > 45) gpuHist[i].p.shift();

      document.getElementById(`g_util_${i}`).innerHTML = `${u} <small>%</small>`;
      renderSparkline(`sp_gutil_${i}`, gpuHist[i].u, 100, "#22c55e");

      const vUsed = (g.vram_used_mib || 0) / 1024;
      const vTot = (g.vram_total_mib || 1) / 1024;
      const vPct = Math.min(100, (vUsed / vTot) * 100);
      document.getElementById(`g_vram_${i}`).innerHTML = `${vUsed.toFixed(2)} <small>/ ${vTot.toFixed(1)} GB</small>`;
      document.getElementById(`g_vram_pct_${i}`).textContent = `${Math.round(vPct)}%`;
      document.getElementById(`g_vbar_${i}`).style.width = vPct.toFixed(1) + "%";
      document.getElementById(`g_vsub_${i}`).textContent = `Free: ${Math.max(0, vTot - vUsed).toFixed(2)} GB`;

      document.getElementById(`g_temp_${i}`).innerHTML = `${t} <small>°C</small>`;
      document.getElementById(`g_pwr_${i}`).textContent = `${(g.power_watts || 0).toFixed(0)} / ${(g.power_limit_watts || 0).toFixed(0)} W`;
      renderSparkline(`sp_gtemp_${i}`, gpuHist[i].t, 90, t > 75 ? "#ef4444" : "#f59e0b");

      document.getElementById(`g_pcie_${i}`).innerHTML = `${pcieTot.toFixed(1)} <small>MB/s</small>`;
      document.getElementById(`g_pcie_sub_${i}`).textContent = `TX ${tx.toFixed(1)} · RX ${rx.toFixed(1)} MB/s`;
      renderSparkline(`sp_gpcie_${i}`, gpuHist[i].p, 500, "#38bdf8");
    });
  }
}

function connectStream() {
  const es = new EventSource("/api/stream");
  es.onmessage = e => { try { renderMetrics(JSON.parse(e.data)); } catch {} };
  es.onerror = () => { es.close(); setTimeout(connectStream, 3000); };
}

function toggleLogs() {
  logsOpen = !logsOpen;
  document.getElementById("log_box").classList.toggle("open", logsOpen);
  if (logsOpen) refreshLogs();
}
async function refreshLogs() {
  if (!logsOpen) return;
  try {
    const r = await fetch("/api/server/logs");
    const j = await r.json();
    const box = document.getElementById("log_box");
    box.textContent = j.logs || "(пусто)";
    box.scrollTop = box.scrollHeight;
  } catch {}
}
setInterval(refreshLogs, 2500);

function copyText(id) {
  const txt = document.getElementById(id).textContent;
  navigator.clipboard?.writeText(txt);
}

function addRecentReq(rec) {
  recentReqs.unshift(rec);
  if (recentReqs.length > 20) recentReqs.pop();
  const tb = document.getElementById("req_tbody");
  tb.innerHTML = recentReqs.map(r => `
    <tr>
      <td>${r.time}</td>
      <td style="color:${r.ok ? "var(--accent-hi)" : "var(--red)"}">● ${r.status}</td>
      <td class="hi">${r.prompt}</td>
      <td class="hi">${r.output}</td>
      <td>${r.pp > 0 ? r.pp.toFixed(1) + " t/s" : "—"}</td>
      <td class="hi">${r.tg > 0 ? r.tg.toFixed(1) + " t/s" : "—"}</td>
      <td>${r.tools || 0}</td>
      <td>${r.dur.toFixed(1)}s</td>
    </tr>
  `).join("");
}

function clearChat() {
  if (abortCtrl) { abortCtrl.abort(); abortCtrl = null; }
  historyMsgs = [];
  ctxUsage = { prompt: 0, output: 0, total: 0 };
  updateContextUI();
  document.getElementById("messages").innerHTML = `
    <div id="empty_state" class="empty-state">
      <h1 class="empty-title">Ask anything</h1>
      <p id="empty_sub" class="empty-sub">Контекст очищен. Готов к новой задаче.</p>
    </div>`;
}

function onInputKey(e) {
  if (e.key === "Enter" && !e.shiftKey) {
    e.preventDefault();
    if (!abortCtrl) sendMessage();
  }
}
function onSendOrStop() {
  if (abortCtrl) { abortCtrl.abort(); abortCtrl = null; setSendBusy(false); }
  else sendMessage();
}
function setSendBusy(busy) {
  serverState.generating = busy;
  const btn = document.getElementById("send_btn");
  btn.classList.toggle("stop", busy);
  btn.innerHTML = busy
    ? `<svg width="14" height="14" viewBox="0 0 24 24" fill="currentColor"><rect x="6" y="6" width="12" height="12" rx="2"/></svg>`
    : `<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2"><line x1="22" y1="2" x2="11" y2="13"/><polygon points="22 2 15 22 11 13 2 9 22 2"/></svg>`;
}

function formatMarkdownBasic(raw) {
  // Safe lightweight markdown for code fences & inline code
  let html = "";
  const parts = raw.split(/(```[\s\S]*?```)/g);
  for (const part of parts) {
    if (part.startsWith("```") && part.endsWith("```")) {
      const inner = part.slice(3, -3).replace(/^\w+\n/, "");
      html += `<pre><code>${escHtml(inner)}</code></pre>`;
    } else {
      html += escHtml(part).replace(/`([^`\n]+)`/g, "<code>$1</code>");
    }
  }
  return html;
}

async function runCodeCheckTool(args) {
  const r = await fetch("/api/tools/check_code", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ language: args.language || "python", code: args.code || "" })
  });
  return await r.json();
}

async function sendMessage() {
  const inp = document.getElementById("chat_input");
  const text = inp.value.trim();
  if (!text || abortCtrl) return;
  inp.value = "";
  inp.style.height = "auto";

  const empty = document.getElementById("empty_state");
  if (empty) empty.remove();

  const list = document.getElementById("messages");
  const uRow = document.createElement("div");
  uRow.className = "msg-row user";
  uRow.innerHTML = `<div class="msg-user">${escHtml(text)}</div>`;
  list.appendChild(uRow);
  historyMsgs.push({ role: "user", content: text });
  scrollToBottom(true);

  const aRow = document.createElement("div");
  aRow.className = "msg-row";
  const aWrap = document.createElement("div");
  aWrap.className = "msg-assistant";
  aRow.appendChild(aWrap);
  list.appendChild(aRow);

  const tStartAll = performance.now();
  let totalToolCalls = 0;
  let lastPP = 0, lastTG = 0, lastPrompt = 0, lastOut = 0;

  abortCtrl = new AbortController();
  setSendBusy(true);

  try {
    // Up to 6 tool-calling rounds
    for (let round = 0; round < 6; round++) {
      const thinkEl = document.createElement("details");
      thinkEl.className = "think-box";
      thinkEl.style.display = "none";
      const thinkSum = document.createElement("summary");
      const thinkBody = document.createElement("div");
      thinkBody.className = "think-body";
      thinkEl.appendChild(thinkSum);
      thinkEl.appendChild(thinkBody);

      const contentEl = document.createElement("div");
      contentEl.className = "msg-content";

      aWrap.appendChild(thinkEl);
      aWrap.appendChild(contentEl);

      const msgsToSend = toolsEnabled
        ? [{ role: "system", content: "You have access to the check_code tool. Whenever you write non-trivial code, call check_code to verify syntax and compilation before finalizing your answer." }, ...historyMsgs]
        : [...historyMsgs];

      const budgetVal = parseInt(document.getElementById("think_budget").value, 10);
      const payload = {
        model: "local-model",
        messages: msgsToSend,
        temperature: thinkMode === "off" ? 0.7 : 0.9,
        top_p: 0.95,
        stream: true,
        stream_options: { include_usage: true },
        timings_per_token: true,
        chat_template_kwargs: { enable_thinking: thinkMode !== "off" }
      };
      if (thinkMode === "off") {
        payload.reasoning_budget_tokens = 0;
      } else {
        payload.reasoning_effort = thinkMode;
        if (budgetVal > 0) payload.reasoning_budget_tokens = budgetVal;
      }
      if (toolsEnabled) {
        payload.tools = CODE_TOOL_SCHEMA;
        payload.tool_choice = "auto";
      }

      const resp = await fetch("/api/chat", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
        signal: abortCtrl.signal
      });
      if (!resp.ok) {
        contentEl.textContent = "Ошибка: " + (await resp.text());
        break;
      }

      const reader = resp.body.getReader();
      const dec = new TextDecoder();
      let buf = "";
      let fullText = "";
      let fullThink = "";
      let thinkToks = 0;
      let tThinkStart = 0;
      const toolCallsMap = {};

      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        buf += dec.decode(value, { stream: true });
        const lines = buf.split("\n");
        buf = lines.pop() || "";

        for (const line of lines) {
          const s = line.trim();
          if (!s.startsWith("data:")) continue;
          const dataStr = s.slice(5).trim();
          if (dataStr === "[DONE]") continue;
          let j;
          try { j = JSON.parse(dataStr); } catch { continue; }

          if (j.usage) {
            lastPrompt = j.usage.prompt_tokens || lastPrompt;
            lastOut = j.usage.completion_tokens || lastOut;
            ctxUsage = { prompt: lastPrompt, output: lastOut, total: j.usage.total_tokens || (lastPrompt + lastOut) };
            updateContextUI();
          }
          if (j.timings) {
            if (j.timings.prompt_per_second) lastPP = j.timings.prompt_per_second;
            if (j.timings.predicted_per_second) {
              lastTG = j.timings.predicted_per_second;
              document.getElementById("m_decode_val").innerHTML = `${lastTG.toFixed(1)} <small>t/s</small>`;
              document.getElementById("m_prefill_val").textContent = lastPP > 0 ? `pp ${lastPP.toFixed(0)} t/s` : "";
              speedHist.push(lastTG); if (speedHist.length > 45) speedHist.shift();
              renderSparkline("sp_speed", speedHist, 65, "#22c55e");
            }
          }

          const choice = j.choices && j.choices[0];
          if (!choice) continue;
          const d = choice.delta || {};

          if (d.reasoning_content) {
            if (!tThinkStart) tThinkStart = performance.now();
            thinkToks++;
            fullThink += d.reasoning_content;
            thinkEl.style.display = "block";
            const sec = ((performance.now() - tThinkStart) / 1000).toFixed(1);
            thinkSum.innerHTML = `<span>Размышления</span><span style="font-family:var(--mono);font-size:11px;">${thinkToks} tok · ${sec}s</span>`;
            thinkBody.textContent = fullThink;
            scrollToBottom(false);
          }
          if (d.content) {
            fullText += d.content;
            contentEl.innerHTML = formatMarkdownBasic(fullText);
            scrollToBottom(false);
          }
          if (d.tool_calls && Array.isArray(d.tool_calls)) {
            for (const tc of d.tool_calls) {
              const idx = tc.index ?? 0;
              if (!toolCallsMap[idx]) {
                toolCallsMap[idx] = { id: tc.id || ("call_" + round + "_" + idx), type: "function", function: { name: "", arguments: "" } };
              }
              if (tc.id) toolCallsMap[idx].id = tc.id;
              if (tc.function?.name) toolCallsMap[idx].function.name += tc.function.name;
              if (tc.function?.arguments) toolCallsMap[idx].function.arguments += tc.function.arguments;
            }
          }
        }
      }

      const toolCalls = Object.values(toolCallsMap);
      if (toolCalls.length === 0) {
        if (fullText) historyMsgs.push({ role: "assistant", content: fullText });
        if (!fullText && !fullThink) contentEl.remove();
        break;
      }

      // Record assistant tool_calls turn
      historyMsgs.push({ role: "assistant", content: fullText || null, tool_calls: toolCalls });

      // Execute each tool call and show live card in chat
      for (const tc of toolCalls) {
        totalToolCalls++;
        let parsedArgs = {};
        try { parsedArgs = JSON.parse(tc.function.arguments || "{}"); } catch {}

        const card = document.createElement("details");
        card.className = "tool-card";
        card.open = false;
        const lang = parsedArgs.language || "code";
        card.innerHTML = `
          <summary>
            <span class="tool-left">
              <svg width="13" height="13" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z"/></svg>
              <span>${escHtml(tc.function.name)}</span>
              <span class="tool-lang">${escHtml(lang)}</span>
            </span>
            <span class="tool-badge run">Проверка...</span>
          </summary>
          <div class="tool-body">
            <div class="tool-out-label">Код</div>
            <pre class="tool-pre">${escHtml(parsedArgs.code || tc.function.arguments || "")}</pre>
            <div class="tool-out-label">Результат</div>
            <pre class="tool-pre tool-res">Запуск проверки...</pre>
          </div>
        `;
        aWrap.appendChild(card);
        scrollToBottom(false);

        let toolRes;
        try {
          toolRes = await runCodeCheckTool(parsedArgs);
        } catch (err) {
          toolRes = { ok: false, output: String(err), duration_ms: 0 };
        }

        const badge = card.querySelector(".tool-badge");
        badge.className = "tool-badge " + (toolRes.ok ? "ok" : "err");
        badge.textContent = (toolRes.ok ? "✓ OK" : "✗ Ошибка") + ` · ${toolRes.duration_ms || 0}ms`;
        card.querySelector(".tool-res").textContent = (toolRes.checker ? `[${toolRes.checker}]\n` : "") + (toolRes.output || (toolRes.ok ? "No errors" : "Failed"));
        if (!toolRes.ok) card.open = true;

        historyMsgs.push({
          role: "tool",
          tool_call_id: tc.id,
          name: tc.function.name,
          content: JSON.stringify(toolRes)
        });
      }
    }

    const dur = (performance.now() - tStartAll) / 1000;
    const meta = document.createElement("div");
    meta.className = "msg-meta";
    meta.textContent = `${lastTG > 0 ? lastTG.toFixed(1) + " tok/s · " : ""}${lastOut} tok · ${dur.toFixed(1)}s` + (totalToolCalls ? ` · tools: ${totalToolCalls}` : "");
    aWrap.appendChild(meta);

    const now = new Date();
    addRecentReq({
      time: now.toTimeString().slice(0, 8),
      status: "Done",
      ok: true,
      prompt: lastPrompt,
      output: lastOut,
      pp: lastPP,
      tg: lastTG,
      tools: totalToolCalls,
      dur
    });
  } catch (e) {
    if (e.name !== "AbortError") {
      const errEl = document.createElement("div");
      errEl.className = "msg-content";
      errEl.style.color = "#fca5a5";
      errEl.textContent = "Ошибка: " + e.message;
      aWrap.appendChild(errEl);
    }
  } finally {
    abortCtrl = null;
    setSendBusy(false);
  }
}

loadProfiles();
connectStream();
</script>
</body>
</html>
)HTML";

} // namespace engine::api
