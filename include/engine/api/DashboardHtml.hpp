#pragma once

#include <string>

namespace engine::api {

inline constexpr const char* kDashboardHtmlPart1 = R"HTML(<!DOCTYPE html>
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

  /* ==================== TAB 1: CHAT SHELL (Left History + Center Chat + Right Settings) ==================== */
  .chat-shell { flex: 1; min-height: 0; display: flex; overflow: hidden; position: relative; }

  /* Left History Sidebar (smooth slide) */
  .chat-sidebar {
    width: 260px; flex-shrink: 0; background: var(--bg-bar); border-right: 1px solid var(--border);
    overflow: hidden; opacity: 1;
    transition: width .22s cubic-bezier(.16,1,.3,1), opacity .18s ease, border-color .22s ease;
  }
  .chat-sidebar.hidden { width: 0; opacity: 0; border-right-color: transparent; pointer-events: none; }
  .sidebar-inner { width: 260px; min-width: 260px; height: 100%; display: flex; flex-direction: column; overflow: hidden; }
  .sidebar-head {
    padding: 12px; border-bottom: 1px solid var(--border);
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
  }
  .sidebar-title { font-size: 12.5px; font-weight: 600; color: var(--text-dim); }
  .sidebar-list { flex: 1; overflow-y: auto; padding: 8px; display: flex; flex-direction: column; gap: 4px; }
  .sidebar-list::-webkit-scrollbar { width: 5px; }
  .sidebar-list::-webkit-scrollbar-thumb { background: #1c212c; border-radius: 3px; }
  .chat-item {
    display: flex; align-items: center; justify-content: space-between; gap: 6px;
    padding: 8px 10px; border-radius: 8px; cursor: pointer; border: 1px solid transparent;
    color: var(--text-dim); font-size: 13px; transition: background .12s, color .12s;
  }
  .chat-item:hover { background: var(--card); color: var(--text); }
  .chat-item.active { background: var(--card-2); color: var(--text); border-color: var(--border-hi); }
  .chat-item-left { display: flex; align-items: center; gap: 7px; min-width: 0; flex: 1; }
  .chat-item-title { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .chat-live-dot { width: 6px; height: 6px; border-radius: 50%; background: var(--accent); flex-shrink: 0; box-shadow: 0 0 6px var(--accent); }
  .chat-item-acts { display: none; align-items: center; gap: 2px; flex-shrink: 0; }
  .chat-item:hover .chat-item-acts, .chat-item.active .chat-item-acts { display: flex; }
  .mini-ico {
    width: 22px; height: 22px; border: none; background: transparent; color: var(--text-muted);
    border-radius: 5px; cursor: pointer; display: inline-flex; align-items: center; justify-content: center;
  }
  .mini-ico:hover { background: #1a1f2b; color: var(--text); }
  .mini-ico.del:hover { color: #fca5a5; }

  /* Left-Edge Thin Vertical Toggle Rail */
  .sidebar-edge-toggle {
    position: absolute; left: 0; top: 50%; transform: translateY(-50%); z-index: 25;
    width: 16px; height: 56px;
    background: var(--card); border: 1px solid var(--border-hi); border-left: none;
    border-radius: 0 8px 8px 0; color: var(--text-dim); cursor: pointer;
    display: flex; align-items: center; justify-content: center; padding: 0;
    transition: width .15s, background .15s, color .15s, border-color .15s;
  }
  .sidebar-edge-toggle:hover {
    width: 20px; background: var(--card-2); color: var(--accent-hi); border-color: rgba(34,197,94,.45);
  }
  .sidebar-edge-toggle svg { width: 12px; height: 12px; stroke: currentColor; fill: none; stroke-width: 2.2; transition: transform .15s; }
  .sidebar-edge-toggle.open svg { transform: rotate(180deg); }

  /* Center Chat Area */
  .chat-wrap { position: relative; flex: 1; min-width: 0; min-height: 0; display: flex; flex-direction: column; }
  .chat-scroll { flex: 1; overflow-y: auto; padding: 26px 20px 22px; scroll-behavior: auto; }
  .chat-scroll::-webkit-scrollbar { width: 6px; }
  .chat-scroll::-webkit-scrollbar-thumb { background: #1e2330; border-radius: 3px; }
  .chat-inner { max-width: 820px; margin: 0 auto; width: 100%; display: flex; flex-direction: column; gap: 18px; min-height: 100%; }

  .empty-state { margin: auto; text-align: center; padding: 48px 16px; }
  .empty-title { font-size: 30px; font-weight: 700; letter-spacing: -0.03em; margin-bottom: 8px; }
  .empty-sub { font-size: 13px; color: var(--text-dim); }

  .undo-banner {
    max-width: 820px; margin: 10px auto 0; width: calc(100% - 40px);
    background: rgba(245,158,11,.1); border: 1px solid rgba(245,158,11,.35); color: #fde68a;
    border-radius: 10px; padding: 8px 12px; font-size: 12.5px;
    display: none; align-items: center; justify-content: space-between; gap: 10px;
  }
  .undo-banner.show { display: flex; }

  .msg-row { display: flex; flex-direction: column; gap: 6px; }
  .msg-row.user { align-items: flex-end; }
  .msg-user {
    max-width: 80%; background: var(--card-2); border: 1px solid var(--border-hi);
    padding: 10px 14px; border-radius: 14px 14px 4px 14px;
    white-space: pre-wrap; word-break: break-word; font-size: 14px;
  }
  .msg-atts { display: flex; flex-wrap: wrap; gap: 6px; margin-bottom: 6px; }
  .att-chip {
    display: inline-flex; align-items: center; gap: 6px;
    background: #0a0c12; border: 1px solid var(--border-hi); border-radius: 7px;
    padding: 3px 8px; font-size: 11.5px; font-family: var(--mono); color: var(--text-dim);
  }
  .att-chip .rm { border: none; background: transparent; color: var(--text-muted); cursor: pointer; font-size: 13px; line-height: 1; padding: 0 2px; }
  .att-chip .rm:hover { color: #fca5a5; }

  .msg-assistant { width: 100%; display: flex; flex-direction: column; gap: 10px; }
  .msg-content { white-space: pre-wrap; word-break: break-word; font-size: 14.5px; line-height: 1.65; color: #e2e8f0; }
  .msg-content pre {
    background: #080a0f; border: 1px solid var(--border); border-radius: 9px;
    padding: 12px 14px; overflow-x: auto; margin: 8px 0; font-family: var(--mono); font-size: 12.5px; line-height: 1.5;
  }
  .msg-content code { font-family: var(--mono); font-size: 12.5px; background: #10131b; padding: 1px 5px; border-radius: 4px; }
  .msg-content pre code { background: transparent; padding: 0; }

  /* Offline LaTeX Math Styling */
  .math-block {
    display: block; margin: 10px 0; padding: 10px 14px; overflow-x: auto; text-align: center;
    background: #080a0f; border: 1px solid var(--border); border-radius: 8px;
    font-family: "Times New Roman", Cambria, Georgia, serif; font-size: 16px; color: #f8fafc;
  }
  .math-inline {
    font-family: "Times New Roman", Cambria, Georgia, serif; font-size: 15.5px; color: #f8fafc; padding: 0 2px;
  }
  .m-frac { display: inline-flex; flex-direction: column; align-items: center; vertical-align: middle; margin: 0 2px; line-height: 1.1; }
  .m-num { border-bottom: 1px solid #cbd5e1; padding: 0 3px 1px; font-size: 0.9em; }
  .m-den { padding: 1px 3px 0; font-size: 0.9em; }
  .m-sqrt { display: inline-flex; align-items: baseline; }
  .m-sqrt-in { border-top: 1px solid #cbd5e1; padding: 0 3px; }

  .msg-footer { display: flex; align-items: center; justify-content: space-between; gap: 10px; flex-wrap: wrap; }
  .msg-meta { font-size: 11.5px; font-family: var(--mono); color: var(--text-muted); font-variant-numeric: tabular-nums; }
  .msg-actions { display: flex; align-items: center; gap: 6px; }
  .msg-act-btn {
    border: 1px solid var(--border); background: transparent; color: var(--text-muted);
    font-size: 11px; padding: 2px 7px; border-radius: 6px; cursor: pointer; font-family: inherit;
  }
  .msg-act-btn:hover { color: var(--text); border-color: var(--border-hi); background: var(--card); }

  /* Thinking Box */
  .think-box { background: #08090d; border: 1px solid var(--border); border-radius: 10px; overflow: hidden; }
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
  .tool-card { background: #080a0f; border: 1px solid var(--border-hi); border-radius: 10px; overflow: hidden; }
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
  .tool-badge.wait { color: var(--blue); background: rgba(56,189,248,.14); }
  .tool-badge.ok { color: var(--accent-hi); background: var(--accent-bg); }
  .tool-badge.err { color: #fca5a5; background: rgba(239,68,68,.15); }
  .tool-confirm-bar {
    display: flex; align-items: center; justify-content: space-between; gap: 8px; flex-wrap: wrap;
    padding: 8px 10px; border-radius: 7px; background: rgba(56,189,248,.07); border: 1px solid rgba(56,189,248,.25);
  }
  .tool-confirm-btns { display: flex; align-items: center; gap: 6px; flex-wrap: wrap; }
  .tool-confirm-btns button {
    font-family: inherit; font-size: 11.5px; font-weight: 500; padding: 4px 10px; border-radius: 6px; cursor: pointer;
    border: 1px solid var(--border-hi); background: var(--card-2); color: var(--text);
  }
  .tool-confirm-btns button.allow { background: var(--accent); border-color: var(--accent); color: #041209; font-weight: 600; }
  .tool-confirm-btns button.allow:hover { background: var(--accent-hi); }
  .tool-confirm-btns button.deny { border-color: rgba(239,68,68,.4); color: #fca5a5; }
  .tool-confirm-btns button.deny:hover { background: rgba(239,68,68,.14); }
  .tool-body { border-top: 1px solid var(--border); padding: 10px 12px; display: flex; flex-direction: column; gap: 8px; }
  .tool-pre {
    background: #050609; border: 1px solid var(--border); border-radius: 6px;
    padding: 8px 10px; font-family: var(--mono); font-size: 11.5px; color: var(--text-dim);
    white-space: pre-wrap; word-break: break-word; max-height: 220px; overflow-y: auto;
  }
  .tool-out-label { font-size: 11px; color: var(--text-muted); text-transform: uppercase; letter-spacing: .04em; }

  /* Floating Scroll-to-Bottom Button */
  .scroll-down-btn {
    position: absolute; right: 24px; bottom: 132px; z-index: 20;
    display: none; align-items: center; gap: 6px;
    background: var(--card-2); border: 1px solid var(--border-hi); color: var(--text);
    padding: 6px 12px; border-radius: 999px; font-size: 12px; cursor: pointer;
    box-shadow: 0 6px 20px rgba(0,0,0,.6);
  }
  .scroll-down-btn.show { display: inline-flex; }
  .scroll-down-btn:hover { border-color: var(--accent); color: var(--accent-hi); }

  /* Composer */
  .composer-outer { flex-shrink: 0; padding: 8px 20px 16px; background: var(--bg); }
  .composer-err {
    max-width: 820px; margin: 0 auto 8px; padding: 8px 12px; border-radius: 9px;
    background: rgba(239,68,68,.12); border: 1px solid rgba(239,68,68,.38); color: #fecaca;
    font-size: 12.5px; display: none; align-items: center; justify-content: space-between; gap: 10px;
  }
  .composer-err.show { display: flex; }
  .composer-queue {
    max-width: 820px; margin: 0 auto 8px; padding: 6px 12px; border-radius: 9px;
    background: rgba(56,189,248,.1); border: 1px solid rgba(56,189,248,.3); color: #bae6fd;
    font-size: 12px; display: none; align-items: center; justify-content: space-between; gap: 10px;
  }
  .composer-queue.show { display: flex; }

  .composer {
    max-width: 820px; margin: 0 auto;
    background: var(--bg-bar); border: 1px solid var(--border-hi); border-radius: 14px;
    padding: 10px 12px 8px; display: flex; flex-direction: column; gap: 8px;
    transition: border-color .15s;
  }
  .composer:focus-within { border-color: #3a4459; }
  .draft-atts { display: none; flex-wrap: wrap; gap: 6px; padding-bottom: 4px; border-bottom: 1px solid #13161e; }
  .draft-atts.show { display: flex; }
  .composer textarea {
    width: 100%; background: transparent; border: none; outline: none; resize: none;
    color: var(--text); font-family: inherit; font-size: 14px; line-height: 1.5;
    min-height: 40px; max-height: 180px;
  }
  .composer textarea::placeholder { color: var(--text-muted); }
  .composer-bar {
    display: flex; align-items: center; justify-content: space-between; gap: 8px;
    padding-top: 4px; border-top: 1px solid #13161e;
  }
  .composer-left { display: flex; align-items: center; gap: 6px; }
  .composer-right { display: flex; align-items: center; gap: 10px; }

  .icon-btn {
    height: 30px; min-width: 30px; padding: 0 8px; border-radius: 8px; border: 1px solid var(--border);
    background: transparent; color: var(--text-dim); cursor: pointer; font-family: inherit; font-size: 12px;
    display: inline-flex; align-items: center; justify-content: center; gap: 6px; transition: all .15s;
  }
  .icon-btn:hover { color: var(--text); background: var(--card-2); border-color: var(--border-hi); }
  .icon-btn.active { color: var(--accent-hi); border-color: rgba(34,197,94,.45); background: var(--accent-bg); }

  .ctx-mini {
    display: flex; flex-direction: column; align-items: flex-end; gap: 3px;
    font-family: var(--mono); font-size: 11px; color: var(--text-dim); font-variant-numeric: tabular-nums;
  }
  .ctx-mini-bar { width: 96px; height: 4px; background: #141821; border-radius: 2px; overflow: hidden; }
  .ctx-mini-fill { height: 100%; width: 0%; background: var(--accent); transition: width .25s; }

  .send-btn {
    width: 34px; height: 34px; border-radius: 9px; border: none;
    background: var(--accent); color: #041209; cursor: pointer;
    display: inline-flex; align-items: center; justify-content: center; transition: background .15s;
  }
  .send-btn:hover { background: var(--accent-hi); }
  .send-btn.stop { background: var(--red); color: #fff; }
  .send-btn:disabled { opacity: .4; cursor: not-allowed; }

  /* Right Settings Drawer (smooth slide) */
  .settings-drawer {
    width: 320px; flex-shrink: 0; background: var(--bg-bar); border-left: 1px solid var(--border);
    overflow: hidden; opacity: 1;
    transition: width .22s cubic-bezier(.16,1,.3,1), opacity .18s ease, border-color .22s ease;
  }
  .settings-drawer.hidden { width: 0; opacity: 0; border-left-color: transparent; pointer-events: none; }
  .drawer-inner { width: 320px; min-width: 320px; height: 100%; display: flex; flex-direction: column; overflow: hidden; }
  .drawer-head {
    padding: 13px 16px; border-bottom: 1px solid var(--border);
    display: flex; align-items: center; justify-content: space-between;
  }
  .drawer-head h3 { font-size: 13.5px; font-weight: 600; }
  .drawer-body {
    flex: 1; overflow-y: auto; padding: 14px 16px 24px;
    display: flex; flex-direction: column; gap: 16px;
  }
  .drawer-body::-webkit-scrollbar { width: 5px; }
  .drawer-body::-webkit-scrollbar-thumb { background: #1c212c; border-radius: 3px; }

  .s-sec { display: flex; flex-direction: column; gap: 10px; padding-bottom: 14px; border-bottom: 1px solid #13161e; }
  .s-sec:last-child { border-bottom: none; }
  .s-sec-title { font-size: 11px; font-weight: 600; text-transform: uppercase; letter-spacing: .06em; color: var(--text-muted); }

  .s-field { display: flex; flex-direction: column; gap: 5px; }
  .s-row { display: flex; align-items: center; justify-content: space-between; gap: 8px; }
  .s-lbl { font-size: 12.5px; color: var(--text); }
  .s-val { font-size: 12px; font-family: var(--mono); color: var(--text-dim); }
  .s-hint { font-size: 11px; color: var(--text-muted); line-height: 1.35; }

  .s-seg {
    display: grid; grid-auto-flow: column; grid-auto-columns: 1fr;
    background: #06070a; border: 1px solid var(--border); border-radius: 8px; padding: 2px; gap: 2px;
  }
  .s-seg button {
    border: none; background: transparent; color: var(--text-dim); font-family: inherit; font-size: 11.5px;
    padding: 5px 4px; border-radius: 6px; cursor: pointer;
  }
  .s-seg button.active { background: var(--card-2); color: var(--accent-hi); font-weight: 600; }

  .s-input, .s-select, .s-textarea {
    width: 100%; background: #06070a; border: 1px solid var(--border); border-radius: 8px;
    color: var(--text); font-family: var(--mono); font-size: 12px; padding: 7px 9px; outline: none;
  }
  .s-input:focus, .s-select:focus, .s-textarea:focus { border-color: var(--border-hi); }
  .s-textarea { font-family: var(--sans); resize: vertical; min-height: 68px; line-height: 1.45; }

  input[type="range"] { width: 100%; accent-color: var(--accent); cursor: pointer; }

  /* Toggle Switch */
  .sw { position: relative; width: 34px; height: 19px; flex-shrink: 0; }
  .sw input { opacity: 0; width: 0; height: 0; }
  .sw-track {
    position: absolute; inset: 0; background: #1b202b; border-radius: 999px; cursor: pointer; transition: background .15s;
  }
  .sw-track::after {
    content: ""; position: absolute; left: 2px; top: 2px; width: 15px; height: 15px;
    border-radius: 50%; background: #cbd5e1; transition: transform .15s;
  }
  .sw input:checked + .sw-track { background: var(--accent); }
  .sw input:checked + .sw-track::after { transform: translateX(15px); background: #041209; }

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
  .arow { display: grid; grid-template-columns: 190px 1fr; gap: 12px; padding: 6px 0; font-size: 13px; border-bottom: 1px solid #12151d; }
  .arow:last-child { border-bottom: none; }
  .arow .k { color: var(--text-dim); }
  .arow .v { color: var(--text); font-family: var(--mono); font-size: 12.5px; display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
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
  <div class="chat-shell">

    <!-- Left Collapsible Saved Chats Sidebar -->
    <aside id="chat_sidebar" class="chat-sidebar hidden">
      <div class="sidebar-inner">
        <div class="sidebar-head">
          <span class="sidebar-title">История чатов</span>
          <div style="display:flex;align-items:center;gap:4px;">
            <button class="btn" style="padding:3px 9px;font-size:12px;" onclick="createNewChat()">+ Новый</button>
            <button class="mini-ico" onclick="updateSetting('showChatsList', false)" title="Свернуть панель">«</button>
          </div>
        </div>
        <div id="sidebar_list" class="sidebar-list"></div>
      </div>
    </aside>

    <!-- Center Chat Area -->
    <div class="chat-wrap">
      <button id="sidebar_edge_btn" class="sidebar-edge-toggle" onclick="updateSetting('showChatsList', !appState.settings.showChatsList)" title="Показать / скрыть историю чатов">
        <svg viewBox="0 0 24 24"><polyline points="9 18 15 12 9 6"/></svg>
      </button>

      <div id="undo_banner" class="undo-banner">
        <span>Диалог возвращён к более раннему сообщению.</span>
        <button class="btn" style="padding:3px 9px;font-size:11.5px;" onclick="undoRewind()">Отменить возврат</button>
      </div>

      <div id="chat_scroll" class="chat-scroll">
        <div id="messages" class="chat-inner"></div>
      </div>

      <button id="scroll_down_btn" class="scroll-down-btn" onclick="scrollToBottom(true)">↓ Вниз</button>

      <div class="composer-outer">
        <div id="composer_err" class="composer-err">
          <span id="composer_err_txt"></span>
          <button class="mini-ico" onclick="hideError()">✕</button>
        </div>
        <div id="composer_queue" class="composer-queue">
          <span id="composer_queue_txt"></span>
          <button class="mini-ico" onclick="clearQueuedForActive()" title="Отменить очередь">✕</button>
        </div>

        <div class="composer">
          <div id="draft_atts" class="draft-atts"></div>
          <textarea id="chat_input" rows="1" placeholder="Напиши задачу или вопрос..." onkeydown="onInputKey(event)" oninput="autoResize(this)"></textarea>
          <input id="file_input" type="file" multiple style="display:none" onchange="onFilesSelected(event)">

          <div class="composer-bar">
            <div class="composer-left">
              <button class="icon-btn" onclick="document.getElementById('file_input').click()" title="Прикрепить файлы (.txt, .md, .json, .csv, .py, .cpp, .js и др.)">
                <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9"><path d="M21.44 11.05l-9.19 9.19a6 6 0 0 1-8.49-8.49l9.19-9.19a4 4 0 0 1 5.66 5.66l-9.2 9.19a2 2 0 0 1-2.83-2.83l8.49-8.48"/></svg>
              </button>
              <button class="icon-btn" onclick="createNewChat()" title="Новый чат">
                <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9"><path d="M21 15a2 2 0 0 1-2 2H7l-4 4V5a2 2 0 0 1 2-2h14a2 2 0 0 1 2 2z"/><line x1="12" y1="8" x2="12" y2="14"/><line x1="9" y1="11" x2="15" y2="11"/></svg>
              </button>
              <button id="settings_btn" class="icon-btn" onclick="toggleSettingsDrawer()" title="Настройки чата">
                <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9c.26.604.852.997 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/></svg>
                <span>Настройки чата</span>
              </button>
            </div>

            <div class="composer-right">
              <div class="ctx-mini" id="ctx_mini" title="Заполненность контекста текущего чата">
                <span id="ctx_mini_txt">0 / 16K tok (0.0%)</span>
                <div class="ctx-mini-bar"><div id="ctx_mini_fill" class="ctx-mini-fill"></div></div>
              </div>
              <button id="send_btn" class="send-btn" onclick="onSendOrStop()" title="Отправить (Enter)">
                <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2"><line x1="22" y1="2" x2="11" y2="13"/><polygon points="22 2 15 22 11 13 2 9 22 2"/></svg>
              </button>
            </div>
          </div>
        </div>
      </div>
    </div>

    <!-- Right Unified Chat Settings Drawer -->
    <aside id="settings_drawer" class="settings-drawer hidden">
      <div class="drawer-inner">
      <div class="drawer-head">
        <h3>Настройки чата</h3>
        <button class="mini-ico" onclick="toggleSettingsDrawer()" title="Свернуть правую панель">»</button>
      </div>
      <div class="drawer-body">

        <!-- Размышление -->
        <div class="s-sec">
          <div class="s-sec-title">Размышление</div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Уровень</span><span class="s-val" id="sv_think">medium</span></div>
            <div class="s-seg" id="seg_think">
              <button data-v="off" onclick="updateSetting('thinkMode','off')">Выкл</button>
              <button data-v="low" onclick="updateSetting('thinkMode','low')">Низк</button>
              <button data-v="medium" onclick="updateSetting('thinkMode','medium')">Сред</button>
              <button data-v="high" onclick="updateSetting('thinkMode','high')">Выс</button>
              <button data-v="xhigh" onclick="updateSetting('thinkMode','xhigh')">Макс</button>
            </div>
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Бюджет размышлений</span><span class="s-val">токены</span></div>
            <select id="s_think_budget" class="s-select" onchange="updateSetting('thinkBudget', parseInt(this.value,10))">
              <option value="-1">Без лимита (∞)</option>
              <option value="512">512 токенов</option>
              <option value="1024">1 024 токена</option>
              <option value="2048">2 048 токенов</option>
              <option value="4096">4 096 токенов</option>
              <option value="8192">8 192 токена</option>
            </select>
          </div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Показывать блок размышлений</div>
              <div class="s-hint">Влияет только на отображение в чате</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_show_think" onchange="updateSetting('showThinking', this.checked)"><span class="sw-track"></span></label>
          </div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Прошлые рассуждения в контексте</div>
              <div class="s-hint">Передавать предыдущие мысли модели</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_prev_think" onchange="updateSetting('includePrevReasoning', this.checked)"><span class="sw-track"></span></label>
          </div>
        </div>

        <!-- Инструменты и рабочая папка -->
        <div class="s-sec">
          <div class="s-sec-title">Инструменты и рабочая папка</div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Инструменты агента</div>
              <div class="s-hint">Код, поиск, URL, ПК, файлы и терминал</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_tools" onchange="updateSetting('toolsEnabled', this.checked)"><span class="sw-track"></span></label>
          </div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Подтверждать каждый вызов</div>
              <div class="s-hint">Кнопки Разрешить / Отклонить в чате</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_confirm_tools" onchange="updateSetting('confirmTools', this.checked)"><span class="sw-track"></span></label>
          </div>
          <div class="s-field">
            <div class="s-lbl">Где выполнять инструменты</div>
            <div class="s-seg" id="seg_tool_target">
              <button data-v="server" onclick="updateSetting('toolTarget','server')">Сервер</button>
              <button data-v="worker" onclick="updateSetting('toolTarget','worker')">Этот ПК (воркер)</button>
            </div>
          </div>
          <div class="s-field" id="worker_url_wrap" style="display:none;">
            <div class="s-row"><span class="s-lbl">URL локального воркера</span></div>
            <input type="text" id="s_worker_url" class="s-input" placeholder="http://127.0.0.1:8091" oninput="updateSetting('workerUrl', this.value.trim())">
            <div class="s-hint">Запусти на этом ПК: ./build/engine worker --port 8091</div>
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Рабочая папка</span><span class="s-hint">необязательно</span></div>
            <input type="text" id="s_workspace" class="s-input" placeholder="Не указана (только проверка кода и ответ в чат)" oninput="updateSetting('workspaceDir', this.value.trim())">
            <div class="s-hint">Без папки файлы на диске не создаются: ИИ проверяет код в песочнице и пишет ответ в чат. Укажите папку для работы с файлами.</div>
          </div>
        </div>

        <!-- Генерация -->
        <div class="s-sec">
          <div class="s-sec-title">Генерация</div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Temperature</span><span class="s-val" id="sv_temp">0.80</span></div>
            <input type="range" id="s_temp" min="0" max="2" step="0.05" oninput="updateSetting('temperature', parseFloat(this.value))">
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Top-p</span><span class="s-val" id="sv_topp">0.95</span></div>
            <input type="range" id="s_topp" min="0" max="1" step="0.01" oninput="updateSetting('topP', parseFloat(this.value))">
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Top-k</span><span class="s-val" id="sv_topk">20</span></div>
            <input type="range" id="s_topk" min="1" max="100" step="1" oninput="updateSetting('topK', parseInt(this.value,10))">
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Max tokens</span><span class="s-hint">пусто = по умолчанию</span></div>
            <input type="number" id="s_max_tok" class="s-input" min="1" placeholder="До конца ответа" oninput="updateSetting('maxTokens', this.value.trim())">
          </div>
          <div class="s-field">
            <div class="s-row"><span class="s-lbl">Seed</span><span class="s-hint">пусто = случайный, 0 = ноль</span></div>
            <input type="number" id="s_seed" class="s-input" placeholder="Случайный" oninput="updateSetting('seed', this.value.trim())">
          </div>
        </div>

        <!-- Системный промпт -->
        <div class="s-sec">
          <div class="s-sec-title">Системный промпт</div>
          <textarea id="s_sys" class="s-textarea" placeholder="Инструкция для модели (применится со следующего запроса)..." oninput="updateSetting('systemPrompt', this.value)"></textarea>
        </div>

        <!-- Отображение -->
        <div class="s-sec">
          <div class="s-sec-title">Отображение</div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Рендер формул LaTeX</div>
              <div class="s-hint">Офлайн, не затрагивает блоки кода</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_math" onchange="updateSetting('renderMath', this.checked)"><span class="sw-track"></span></label>
          </div>
        </div>

        <!-- Чаты -->
        <div class="s-sec">
          <div class="s-sec-title">Чаты</div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Показывать список чатов</div>
              <div class="s-hint">Скрытие сохраняет всю историю</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_show_list" onchange="updateSetting('showChatsList', this.checked)"><span class="sw-track"></span></label>
          </div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Редактирование и возврат</div>
              <div class="s-hint">Изменение, повтор и откат сообщений</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_edit_rewind" onchange="updateSetting('editAndRewind', this.checked)"><span class="sw-track"></span></label>
          </div>
          <div class="s-field">
            <div class="s-lbl">Отправка во время генерации</div>
            <div class="s-seg" id="seg_busy_mode">
              <button data-v="wait" onclick="updateSetting('sendWhileBusy','wait')">Ждать</button>
              <button data-v="queue" onclick="updateSetting('sendWhileBusy','queue')">После</button>
              <button data-v="interrupt" onclick="updateSetting('sendWhileBusy','interrupt')">Прервать</button>
            </div>
          </div>
        </div>

        <!-- Другие приложения -->
        <div class="s-sec">
          <div class="s-sec-title">Другие приложения</div>
          <div class="s-row">
            <div>
              <div class="s-lbl">Настройки для API-клиентов</div>
              <div class="s-hint">Применять к /v1/chat/completions, если клиент не задал параметры явно</div>
            </div>
            <label class="sw"><input type="checkbox" id="s_api_defaults" onchange="updateSetting('applyToApiClients', this.checked)"><span class="sw-track"></span></label>
          </div>
        </div>

      </div>
      </div>
    </aside>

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
          <span class="k">Troxl OpenAI API</span>
          <span class="v"><span id="ab_url">—</span> <button class="copy-btn" onclick="copyText('ab_url', this)">Copy</button></span>
        </div>
        <div class="arow">
          <span class="k">Direct llama-server</span>
          <span class="v"><span id="ab_direct_url">—</span> <button class="copy-btn" onclick="copyText('ab_direct_url', this)">Copy</button></span>
        </div>
        <div class="arow">
          <span class="k">Code verifier API</span>
          <span class="v"><span id="ab_tool_url">—</span> <button class="copy-btn" onclick="copyText('ab_tool_url', this)">Copy</button></span>
        </div>
      </div>
    </div>
  </div>
</section>

)HTML";

inline constexpr const char* kDashboardHtmlPart2 = R"HTML(<script>
const STORAGE_KEY = "troxl_state_v2";
const SUPPORTED_EXTS = new Set([
  "txt","md","markdown","json","csv","tsv","py","cpp","cc","cxx","c","h","hpp","hh",
  "js","mjs","cjs","ts","tsx","jsx","html","htm","css","scss","sh","bash","zsh",
  "rs","go","java","kt","swift","rb","php","sql","xml","yaml","yml","toml","ini","cfg",
  "conf","log","cmake","makefile","dockerfile","gitignore","env","lua","r","m","tex"
]);
const UNSUPPORTED_EXPLAIN = {
  pdf: "Формат PDF пока не поддерживается: в Troxl не подключён PDF-экстрактор.",
  png: "Изображения (.png) пока не поддерживаются: модель запущена без vision-проектора (mmproj).",
  jpg: "Изображения (.jpg) пока не поддерживаются: модель запущена без vision-проектора (mmproj).",
  jpeg: "Изображения (.jpeg) пока не поддерживаются: модель запущена без vision-проектора (mmproj).",
  webp: "Изображения (.webp) пока не поддерживаются: модель запущена без vision-проектора (mmproj).",
  gif: "Изображения (.gif) пока не поддерживаются: модель запущена без vision-проектора (mmproj).",
  heic: "Изображения (.heic) пока не поддерживаются: модель запущена без vision-проектора (mmproj)."
};

const AGENT_TOOLS_BASE = [
  {
    type: "function",
    function: {
      name: "check_code",
      description: "Check syntax and compilation of code without executing it. Supports python, javascript, typescript, cpp, c, bash, rust, go, json, html.",
      parameters: {
        type: "object",
        properties: {
          language: { type: "string", enum: ["python","javascript","typescript","cpp","c","bash","rust","go","json","html"] },
          code: { type: "string" }
        },
        required: ["language","code"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "run_code",
      description: "Execute a self-contained code snippet in a temporary sandbox directory (10s timeout) and return stdout/stderr. Supports python, javascript, bash, cpp, c.",
      parameters: {
        type: "object",
        properties: {
          language: { type: "string", enum: ["python","javascript","bash","cpp","c"] },
          code: { type: "string" }
        },
        required: ["language","code"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "web_search",
      description: "Search the web via DuckDuckGo and return titles, URLs, and snippets.",
      parameters: {
        type: "object",
        properties: {
          query: { type: "string" },
          max_results: { type: "integer" }
        },
        required: ["query"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "fetch_url",
      description: "Fetch an http/https webpage and extract readable plain text.",
      parameters: {
        type: "object",
        properties: {
          url: { type: "string" },
          max_chars: { type: "integer" }
        },
        required: ["url"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "system_info",
      description: "Get live CPU, RAM, and GPU telemetry (temperature, VRAM, utilization) from the host executing tools.",
      parameters: { type: "object", properties: {} }
    }
  }
];

const AGENT_TOOLS_WORKSPACE = [
  {
    type: "function",
    function: {
      name: "list_files",
      description: "List files and directories inside the configured workspace folder (up to depth 3).",
      parameters: {
        type: "object",
        properties: {
          path: { type: "string" },
          max_entries: { type: "integer" }
        }
      }
    }
  },
  {
    type: "function",
    function: {
      name: "read_file",
      description: "Read numbered lines of a text file inside the configured workspace folder.",
      parameters: {
        type: "object",
        properties: {
          path: { type: "string" },
          start_line: { type: "integer" },
          end_line: { type: "integer" }
        },
        required: ["path"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "write_file",
      description: "Create or overwrite a file inside the configured workspace folder.",
      parameters: {
        type: "object",
        properties: {
          path: { type: "string" },
          content: { type: "string" }
        },
        required: ["path","content"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "edit_file",
      description: "Replace an exact text snippet inside a file in the configured workspace folder.",
      parameters: {
        type: "object",
        properties: {
          path: { type: "string" },
          target: { type: "string" },
          replacement: { type: "string" }
        },
        required: ["path","target","replacement"]
      }
    }
  },
  {
    type: "function",
    function: {
      name: "run_shell",
      description: "Execute a shell command inside the configured workspace folder (15s timeout).",
      parameters: {
        type: "object",
        properties: {
          command: { type: "string" }
        },
        required: ["command"]
      }
    }
  }
];

const DEFAULT_SETTINGS = {
  thinkMode: "medium",
  thinkBudget: -1,
  showThinking: true,
  includePrevReasoning: false,
  toolsEnabled: true,
  confirmTools: true,
  toolTarget: "server",
  workerUrl: "http://127.0.0.1:8091",
  workspaceDir: "",
  temperature: 0.8,
  topP: 0.95,
  topK: 20,
  maxTokens: "",
  seed: "",
  systemPrompt: "",
  renderMath: true,
  showChatsList: true,
  editAndRewind: true,
  sendWhileBusy: "wait",
  applyToApiClients: false
};

let appState = {
  settings: { ...DEFAULT_SETTINGS },
  chats: [],
  activeChatId: null
};
let draftAttachments = [];
let activeJobs = {}; // chatId -> { abortCtrl }
let queuedByChat = {}; // chatId -> [{ text, attachments }]
let chatApprovedTools = {}; // chatId -> Set(toolName)
let pendingApprovals = {}; // approvalId -> { resolve }
let profiles = [];
let selectedProfile = "";
let serverState = { running: false, ready: false, moe_cache_mib: 0, context_size: 16384 };
let autoScroll = true;
let recentReqs = [];
let speedHist = [];
let gpuHist = {};
let logsOpen = false;
let settingsOpen = false;
let apiSyncTimer = null;

function escHtml(s) {
  return String(s ?? "").replace(/&/g,"&amp;").replace(/</g,"&lt;").replace(/>/g,"&gt;").replace(/"/g,"&quot;");
}
function fmtNum(n) { return Math.round(n || 0).toLocaleString("ru-RU"); }
function fmtCtx(n) { return !n ? "16K" : (n >= 1024 ? Math.round(n / 1024) + "K" : String(n)); }
function fmtBytes(b) { return b < 1024 ? b + " B" : (b < 1048576 ? (b/1024).toFixed(1) + " KB" : (b/1048576).toFixed(1) + " MB"); }
function uid() { return "c_" + Date.now().toString(36) + "_" + Math.random().toString(36).slice(2, 7); }

function saveState() {
  try {
    const slim = {
      settings: appState.settings,
      activeChatId: appState.activeChatId,
      chats: appState.chats.slice(0, 60)
    };
    localStorage.setItem(STORAGE_KEY, JSON.stringify(slim));
  } catch (e) {}
}

function loadState() {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) {
      const parsed = JSON.parse(raw);
      appState.settings = { ...DEFAULT_SETTINGS, ...(parsed.settings || {}) };
      appState.chats = Array.isArray(parsed.chats) ? parsed.chats : [];
      appState.activeChatId = parsed.activeChatId || null;
    }
  } catch (e) {}
  // Deduplicate empty chats on load (keep at most one empty chat)
  let seenEmpty = false;
  appState.chats = appState.chats.filter(c => {
    if (!c.messages || c.messages.length === 0) {
      if (seenEmpty) return false;
      seenEmpty = true;
    }
    return true;
  });
  if (!appState.chats.length) {
    const c = makeEmptyChat();
    appState.chats.push(c);
    appState.activeChatId = c.id;
  }
  if (!appState.chats.find(c => c.id === appState.activeChatId)) {
    appState.activeChatId = appState.chats[0].id;
  }
}

function makeEmptyChat() {
  return {
    id: uid(),
    title: "Новый чат",
    createdAt: Date.now(),
    messages: [],
    usage: { prompt: 0, output: 0, total: 0 },
    rewindSnapshot: null
  };
}

function getActiveChat() {
  let c = appState.chats.find(x => x.id === appState.activeChatId);
  if (!c) { c = makeEmptyChat(); appState.chats.unshift(c); appState.activeChatId = c.id; }
  return c;
}
function getChatById(id) { return appState.chats.find(x => x.id === id); }

function showError(msg) {
  document.getElementById("composer_err_txt").textContent = msg;
  document.getElementById("composer_err").classList.add("show");
}
function hideError() {
  document.getElementById("composer_err").classList.remove("show");
}

function switchTab(tab) {
  document.querySelectorAll(".seg-btn[data-tab]").forEach(b => b.classList.toggle("active", b.dataset.tab === tab));
  document.querySelectorAll(".view").forEach(v => v.classList.toggle("active", v.id === "view_" + tab));
}

function toggleSettingsDrawer() {
  settingsOpen = !settingsOpen;
  document.getElementById("settings_drawer").classList.toggle("hidden", !settingsOpen);
  document.getElementById("settings_btn").classList.toggle("active", settingsOpen);
}

function syncSettingsUI() {
  const s = appState.settings;
  document.getElementById("sv_think").textContent = s.thinkMode;
  document.querySelectorAll("#seg_think button").forEach(b => b.classList.toggle("active", b.dataset.v === s.thinkMode));
  const bud = document.getElementById("s_think_budget");
  bud.value = String(s.thinkBudget);
  bud.disabled = (s.thinkMode === "off");
  bud.style.opacity = s.thinkMode === "off" ? "0.45" : "1";

  document.getElementById("s_show_think").checked = !!s.showThinking;
  document.getElementById("s_prev_think").checked = !!s.includePrevReasoning;
  document.getElementById("s_tools").checked = !!s.toolsEnabled;
  document.getElementById("s_confirm_tools").checked = !!s.confirmTools;
  document.querySelectorAll("#seg_tool_target button").forEach(b => b.classList.toggle("active", b.dataset.v === s.toolTarget));
  document.getElementById("worker_url_wrap").style.display = s.toolTarget === "worker" ? "flex" : "none";
  document.getElementById("s_worker_url").value = s.workerUrl || "http://127.0.0.1:8091";
  document.getElementById("s_workspace").value = s.workspaceDir || "";

  document.getElementById("s_temp").value = s.temperature;
  document.getElementById("sv_temp").textContent = Number(s.temperature).toFixed(2);
  document.getElementById("s_topp").value = s.topP;
  document.getElementById("sv_topp").textContent = Number(s.topP).toFixed(2);
  document.getElementById("s_topk").value = s.topK;
  document.getElementById("sv_topk").textContent = String(s.topK);
  document.getElementById("s_max_tok").value = s.maxTokens;
  document.getElementById("s_seed").value = s.seed;
  document.getElementById("s_sys").value = s.systemPrompt;

  document.getElementById("s_math").checked = !!s.renderMath;
  document.getElementById("s_show_list").checked = !!s.showChatsList;
  document.getElementById("s_edit_rewind").checked = !!s.editAndRewind;
  document.querySelectorAll("#seg_busy_mode button").forEach(b => b.classList.toggle("active", b.dataset.v === s.sendWhileBusy));
  document.getElementById("s_api_defaults").checked = !!s.applyToApiClients;

  document.getElementById("chat_sidebar").classList.toggle("hidden", !s.showChatsList);
  const edgeBtn = document.getElementById("sidebar_edge_btn");
  if (edgeBtn) edgeBtn.classList.toggle("open", !!s.showChatsList);
}

function buildApiDefaultsPayload() {
  const s = appState.settings;
  const defs = {
    temperature: Number(s.temperature),
    top_p: Number(s.topP),
    top_k: parseInt(s.topK, 10),
    chat_template_kwargs: { enable_thinking: s.thinkMode !== "off" }
  };
  if (s.thinkMode === "off") {
    defs.reasoning_budget_tokens = 0;
  } else {
    if (s.thinkMode === "low" || s.thinkMode === "high" || s.thinkMode === "xhigh") {
      defs.reasoning_effort = s.thinkMode;
    }
    if (s.thinkBudget > 0) defs.reasoning_budget_tokens = s.thinkBudget;
  }
  if (s.maxTokens !== "" && !isNaN(parseInt(s.maxTokens, 10))) {
    defs.max_tokens = parseInt(s.maxTokens, 10);
  }
  if (s.seed !== "" && !isNaN(parseInt(s.seed, 10))) {
    defs.seed = parseInt(s.seed, 10);
  }
  return { apply_to_api_clients: !!s.applyToApiClients, defaults: defs };
}

function syncApiDefaultsDebounced() {
  clearTimeout(apiSyncTimer);
  apiSyncTimer = setTimeout(() => {
    fetch("/api/chat/defaults", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(buildApiDefaultsPayload())
    }).catch(() => {});
  }, 250);
}

function updateSetting(key, val) {
  appState.settings[key] = val;
  saveState();
  syncSettingsUI();
  if (key === "showThinking" || key === "renderMath" || key === "editAndRewind") {
    renderActiveChat();
  }
  if (key === "sendWhileBusy") {
    updateSendBtnUI();
  }
  syncApiDefaultsDebounced();
}

/* ==================== OFFLINE LATEX MATH RENDERER ==================== */
const LATEX_SYMS = {
  "\\alpha":"α","\\beta":"β","\\gamma":"γ","\\delta":"δ","\\epsilon":"ε","\\varepsilon":"ε",
  "\\zeta":"ζ","\\eta":"η","\\theta":"θ","\\iota":"ι","\\kappa":"κ","\\lambda":"λ",
  "\\mu":"μ","\\nu":"ν","\\xi":"ξ","\\pi":"π","\\rho":"ρ","\\sigma":"σ","\\tau":"τ",
  "\\upsilon":"υ","\\phi":"φ","\\varphi":"φ","\\chi":"χ","\\psi":"ψ","\\omega":"ω",
  "\\Gamma":"Γ","\\Delta":"Δ","\\Theta":"Θ","\\Lambda":"Λ","\\Xi":"Ξ","\\Pi":"Π",
  "\\Sigma":"Σ","\\Phi":"Φ","\\Psi":"Ψ","\\Omega":"Ω",
  "\\infty":"∞","\\pm":"±","\\mp":"∓","\\times":"×","\\div":"÷","\\cdot":"·",
  "\\le":"≤","\\leq":"≤","\\ge":"≥","\\geq":"≥","\\ne":"≠","\\neq":"≠","\\approx":"≈","\\equiv":"≡",
  "\\to":"→","\\rightarrow":"→","\\leftarrow":"←","\\Rightarrow":"⇒","\\Leftarrow":"⇐","\\Leftrightarrow":"⇔",
  "\\in":"∈","\\notin":"∉","\\subset":"⊂","\\subseteq":"⊆","\\cup":"∪","\\cap":"∩",
  "\\forall":"∀","\\exists":"∃","\\nabla":"∇","\\partial":"∂","\\sum":"∑","\\prod":"∏","\\int":"∫",
  "\\ldots":"…","\\cdots":"⋯","\\dots":"…","\\quad":"  ","\\qquad":"    ","\\,":" ","\\;":" ","\\!":""
};

function renderLatexExpr(tex) {
  let s = escHtml(tex.trim());
  s = s.replace(/\\left([(\[{|.])/g, "$1").replace(/\\right([)\]}|.])/g, "$1");
  // \text{...}, \mathrm{...}, \mathbf{...}
  s = s.replace(/\\(?:text|mathrm|operatorname)\{([^{}]*)\}/g, "<span style='font-style:normal'>$1</span>");
  s = s.replace(/\\(?:mathbf|boldsymbol)\{([^{}]*)\}/g, "<b>$1</b>");
  // \frac{a}{b} (up to 3 nesting levels)
  for (let i = 0; i < 3; i++) {
    s = s.replace(/\\frac\{([^{}]+)\}\{([^{}]+)\}/g, "<span class='m-frac'><span class='m-num'>$1</span><span class='m-den'>$2</span></span>");
  }
  // \sqrt{x}
  s = s.replace(/\\sqrt\{([^{}]+)\}/g, "<span class='m-sqrt'>√<span class='m-sqrt-in'>$1</span></span>");
  // Symbols
  for (const [k, v] of Object.entries(LATEX_SYMS)) {
    s = s.split(k).join(v);
  }
  // Superscripts & subscripts
  s = s.replace(/\^\{([^{}]+)\}/g, "<sup>$1</sup>").replace(/\^([A-Za-z0-9])/g, "<sup>$1</sup>");
  s = s.replace(/_\{([^{}]+)\}/g, "<sub>$1</sub>").replace(/_([A-Za-z0-9])/g, "<sub>$1</sub>");
  return s;
}

function formatRichText(raw) {
  const doMath = !!appState.settings.renderMath;
  let out = "";
  // Split fenced code blocks first so LaTeX NEVER touches code
  const parts = String(raw || "").split(/(```[\s\S]*?```)/g);
  for (const part of parts) {
    if (part.startsWith("```") && part.endsWith("```")) {
      const inner = part.slice(3, -3).replace(/^[A-Za-z0-9_+-]*\n/, "");
      out += `<pre><code>${escHtml(inner)}</code></pre>`;
      continue;
    }
    // Split inline code spans so LaTeX NEVER touches inline code
    const segs = part.split(/(`[^`\n]+`)/g);
    for (const seg of segs) {
      if (seg.startsWith("`") && seg.endsWith("`") && seg.length >= 2) {
        out += `<code>${escHtml(seg.slice(1, -1))}</code>`;
      } else if (!doMath) {
        out += escHtml(seg);
      } else {
        // Offline LaTeX: block $$...$$ / \[...\] then inline $...$ / \(...\)
        let chunk = seg;
        const placeholders = [];
        const stash = (html) => {
          const idx = placeholders.length;
          placeholders.push(html);
          return `\u0000M${idx}\u0000`;
        };
        chunk = chunk.replace(/\$\$([\s\S]+?)\$\$/g, (_, m) => stash(`<span class="math-block">${renderLatexExpr(m)}</span>`));
        chunk = chunk.replace(/\\\[([\s\S]+?)\\\]/g, (_, m) => stash(`<span class="math-block">${renderLatexExpr(m)}</span>`));
        chunk = chunk.replace(/\\\((.+?)\\\)/g, (_, m) => stash(`<span class="math-inline">${renderLatexExpr(m)}</span>`));
        chunk = chunk.replace(/(?<!\\)\$([^$\n]+?)\$/g, (_, m) => stash(`<span class="math-inline">${renderLatexExpr(m)}</span>`));
        chunk = escHtml(chunk);
        chunk = chunk.replace(/\u0000M(\d+)\u0000/g, (_, idx) => placeholders[Number(idx)]);
        out += chunk;
      }
    }
  }
  return out;
}

/* ==================== ATTACHMENTS ==================== */
function renderDraftAttachments() {
  const el = document.getElementById("draft_atts");
  if (!draftAttachments.length) { el.classList.remove("show"); el.innerHTML = ""; return; }
  el.classList.add("show");
  el.innerHTML = draftAttachments.map((a, i) => `
    <span class="att-chip">
      <span>${escHtml(a.name)}</span>
      <span style="color:var(--text-muted)">${fmtBytes(a.size)}</span>
      <button class="rm" onclick="removeDraftAtt(${i})" title="Удалить">×</button>
    </span>
  `).join("");
}
function removeDraftAtt(i) {
  draftAttachments.splice(i, 1);
  renderDraftAttachments();
}

async function onFilesSelected(e) {
  hideError();
  const files = Array.from(e.target.files || []);
  e.target.value = "";
  for (const f of files) {
    const ext = (f.name.includes(".") ? f.name.split(".").pop().toLowerCase() : "txt");
    if (UNSUPPORTED_EXPLAIN[ext]) {
      showError(`${f.name}: ${UNSUPPORTED_EXPLAIN[ext]}`);
      continue;
    }
    if (!SUPPORTED_EXTS.has(ext) && f.type && !f.type.startsWith("text/") && f.type !== "application/json") {
      showError(`${f.name}: формат .${ext} не поддерживается (поддерживаются текстовые файлы и исходный код).`);
      continue;
    }
    if (f.size > 2 * 1024 * 1024) {
      showError(`${f.name}: файл слишком большой (${fmtBytes(f.size)}, лимит 2 MB).`);
      continue;
    }
    try {
      const text = await f.text();
      if (text.includes("\u0000")) {
        showError(`${f.name}: бинарный файл не поддерживается.`);
        continue;
      }
      draftAttachments.push({ name: f.name, ext, size: f.size, content: text });
    } catch (err) {
      showError(`${f.name}: не удалось прочитать файл (${err.message || err}).`);
    }
  }
  renderDraftAttachments();
}

/* ==================== CHAT LIST & HISTORY ==================== */
function renderSidebar() {
  const list = document.getElementById("sidebar_list");
  list.innerHTML = appState.chats.map(c => {
    const active = c.id === appState.activeChatId;
    const busy = !!activeJobs[c.id];
    return `
      <div class="chat-item ${active ? "active" : ""}" onclick="selectChat('${c.id}')">
        <div class="chat-item-left">
          ${busy ? '<span class="chat-live-dot" title="Генерация..."></span>' : ""}
          <span class="chat-item-title">${escHtml(c.title)}</span>
        </div>
        <div class="chat-item-acts" onclick="event.stopPropagation()">
          <button class="mini-ico" onclick="renameChat('${c.id}')" title="Переименовать">✎</button>
          <button class="mini-ico del" onclick="deleteChat('${c.id}')" title="Удалить">✕</button>
        </div>
      </div>
    `;
  }).join("");
}

function createNewChat() {
  const cur = getActiveChat();
  if (cur && cur.messages.length === 0) {
    document.getElementById("chat_input").focus();
    return;
  }
  const existingEmpty = appState.chats.find(c => c.messages.length === 0);
  if (existingEmpty) {
    appState.activeChatId = existingEmpty.id;
  } else {
    const c = makeEmptyChat();
    appState.chats.unshift(c);
    appState.activeChatId = c.id;
  }
  draftAttachments = [];
  renderDraftAttachments();
  hideError();
  saveState();
  renderSidebar();
  renderActiveChat();
  document.getElementById("chat_input").focus();
}

function selectChat(id) {
  if (!getChatById(id)) return;
  appState.activeChatId = id;
  saveState();
  renderSidebar();
  renderActiveChat();
}

function renameChat(id) {
  const c = getChatById(id);
  if (!c) return;
  const next = prompt("Новое название чата:", c.title);
  if (next && next.trim()) {
    c.title = next.trim().slice(0, 80);
    c.titleManual = true;
    saveState();
    renderSidebar();
  }
}

function deleteChat(id) {
  if (activeJobs[id]) { activeJobs[id].abortCtrl.abort(); delete activeJobs[id]; }
  delete queuedByChat[id];
  appState.chats = appState.chats.filter(c => c.id !== id);
  if (!appState.chats.length) {
    const fresh = makeEmptyChat();
    appState.chats.push(fresh);
    appState.activeChatId = fresh.id;
  } else if (appState.activeChatId === id) {
    appState.activeChatId = appState.chats[0].id;
  }
  saveState();
  renderSidebar();
  renderActiveChat();
}

/* ==================== SMART AUTO-SCROLL ==================== */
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

/* ==================== RENDER MESSAGES + EDIT / REWIND / REGEN ==================== */
function renderActiveChat() {
  const chat = getActiveChat();
  const list = document.getElementById("messages");
  const s = appState.settings;

  document.getElementById("undo_banner").classList.toggle("show", !!chat.rewindSnapshot);
  updateContextUI();
  updateQueueBanner();
  updateSendBtnUI();

  if (!chat.messages.length) {
    const modelBase = serverState.model_name || "Локальный инференс";
    list.innerHTML = `
      <div class="empty-state">
        <h1 class="empty-title">Ask anything</h1>
        <p class="empty-sub">${escHtml(modelBase)} · ${fmtCtx(serverState.context_size)} · локально на этом ПК</p>
      </div>`;
    return;
  }

  list.innerHTML = "";
  chat.messages.forEach((m, idx) => {
    const row = document.createElement("div");
    if (m.role === "user") {
      row.className = "msg-row user";
      const attHtml = (m.attachments && m.attachments.length)
        ? `<div class="msg-atts">${m.attachments.map(a => `<span class="att-chip">${escHtml(a.name)}</span>`).join("")}</div>`
        : "";
      const acts = s.editAndRewind ? `
        <div class="msg-actions">
          <button class="msg-act-btn" onclick="editUserMessage(${idx})">Изменить</button>
          <button class="msg-act-btn" onclick="rewindTo(${idx})">Вернуться сюда</button>
        </div>` : "";
      row.innerHTML = `<div class="msg-user">${attHtml}${escHtml(m.displayText ?? m.content ?? "")}</div>${acts}`;
    } else if (m.role === "assistant") {
      row.className = "msg-row";
      const wrap = document.createElement("div");
      wrap.className = "msg-assistant";

      if (m.thinking && s.showThinking) {
        const det = document.createElement("details");
        det.className = "think-box";
        det.open = !!m.streaming;
        det.innerHTML = `
          <summary><span>Размышления</span><span style="font-family:var(--mono);font-size:11px;">${m.thinkMeta || ""}</span></summary>
          <div class="think-body">${escHtml(m.thinking)}</div>`;
        wrap.appendChild(det);
      }

      if (m.toolCards && m.toolCards.length) {
        for (const tc of m.toolCards) {
          const card = document.createElement("details");
          card.className = "tool-card";
          card.open = (tc.status === "err" || tc.status === "confirm");
          const bCls = tc.status === "ok" ? "ok" : (tc.status === "err" ? "err" : (tc.status === "confirm" ? "wait" : "run"));
          const bTxt = tc.status === "ok" ? `✓ OK · ${tc.ms || 0}ms`
                     : (tc.status === "err" ? `✗ Ошибка · ${tc.ms || 0}ms`
                     : (tc.status === "confirm" ? "Ждёт подтверждения" : "Выполнение..."));
          const confirmHtml = tc.status === "confirm" ? `
            <div class="tool-confirm-bar">
              <span style="font-size:11.5px;color:#bae6fd;">Выполнить на: <b>${escHtml(tc.target || "Сервер")}</b></span>
              <div class="tool-confirm-btns">
                <button class="allow" onclick="resolveToolApproval('${tc.id}','allow')">Разрешить</button>
                <button onclick="resolveToolApproval('${tc.id}','always')">Всегда в этом чате</button>
                <button class="deny" onclick="resolveToolApproval('${tc.id}','deny')">Отклонить</button>
              </div>
            </div>` : "";
          card.innerHTML = `
            <summary>
              <span class="tool-left"><span>${escHtml(tc.name)}</span>${tc.badge ? `<span class="tool-lang">${escHtml(tc.badge)}</span>` : ""}</span>
              <span class="tool-badge ${bCls}">${bTxt}</span>
            </summary>
            <div class="tool-body">
              ${confirmHtml}
              <div class="tool-out-label">Аргументы</div>
              <pre class="tool-pre">${escHtml(tc.code || "")}</pre>
              ${tc.status !== "confirm" ? `<div class="tool-out-label">Результат</div><pre class="tool-pre">${escHtml(tc.result || "...")}</pre>` : ""}
            </div>`;
          wrap.appendChild(card);
        }
      }

      if (m.content || m.streaming) {
        const cEl = document.createElement("div");
        cEl.className = "msg-content";
        cEl.innerHTML = formatRichText(m.content || "");
        wrap.appendChild(cEl);
      }

      const foot = document.createElement("div");
      foot.className = "msg-footer";
      const meta = document.createElement("div");
      meta.className = "msg-meta";
      meta.textContent = m.meta || (m.streaming ? "Генерация..." : "");
      foot.appendChild(meta);

      if (s.editAndRewind && !m.streaming) {
        const acts = document.createElement("div");
        acts.className = "msg-actions";
        acts.innerHTML = `
          <button class="msg-act-btn" onclick="editAssistantMessage(${idx})">Изменить</button>
          <button class="msg-act-btn" onclick="regenerateAt(${idx})">Повторить</button>
          <button class="msg-act-btn" onclick="rewindTo(${idx})">Вернуться сюда</button>`;
        foot.appendChild(acts);
      }
      wrap.appendChild(foot);
      row.appendChild(wrap);
    }
    list.appendChild(row);
  });
}

function editUserMessage(idx) {
  const chat = getActiveChat();
  const m = chat.messages[idx];
  if (!m) return;
  const next = prompt("Редактировать сообщение:", m.displayText ?? m.content ?? "");
  if (next === null) return;
  chat.rewindSnapshot = JSON.parse(JSON.stringify(chat.messages));
  m.displayText = next;
  m.content = composeUserModelContent(next, m.attachments || []);
  chat.messages = chat.messages.slice(0, idx + 1);
  saveState();
  renderActiveChat();
  runGenerationForChat(chat.id);
}

function editAssistantMessage(idx) {
  const chat = getActiveChat();
  const m = chat.messages[idx];
  if (!m) return;
  const next = prompt("Редактировать ответ:", m.content || "");
  if (next === null) return;
  m.content = next;
  saveState();
  renderActiveChat();
}

function regenerateAt(idx) {
  const chat = getActiveChat();
  if (activeJobs[chat.id]) return;
  chat.rewindSnapshot = JSON.parse(JSON.stringify(chat.messages));
  chat.messages = chat.messages.slice(0, idx);
  saveState();
  renderActiveChat();
  runGenerationForChat(chat.id);
}

function rewindTo(idx) {
  const chat = getActiveChat();
  if (activeJobs[chat.id]) { activeJobs[chat.id].abortCtrl.abort(); delete activeJobs[chat.id]; }
  chat.rewindSnapshot = JSON.parse(JSON.stringify(chat.messages));
  chat.messages = chat.messages.slice(0, idx + 1);
  saveState();
  renderActiveChat();
}

function undoRewind() {
  const chat = getActiveChat();
  if (!chat.rewindSnapshot) return;
  chat.messages = chat.rewindSnapshot;
  chat.rewindSnapshot = null;
  saveState();
  renderActiveChat();
}

function updateQueueBanner() {
  const chat = getActiveChat();
  const q = queuedByChat[chat.id] || [];
  const el = document.getElementById("composer_queue");
  if (!q.length) { el.classList.remove("show"); return; }
  el.classList.add("show");
  document.getElementById("composer_queue_txt").textContent = `В очереди (${q.length}): «${q[0].text.slice(0, 60)}»`;
}
function clearQueuedForActive() {
  delete queuedByChat[getActiveChat().id];
  updateQueueBanner();
}

function updateSendBtnUI() {
  const chat = getActiveChat();
  const busy = !!activeJobs[chat.id];
  const mode = appState.settings.sendWhileBusy;
  const btn = document.getElementById("send_btn");
  if (busy && mode === "wait") {
    btn.className = "send-btn stop";
    btn.title = "Остановить генерацию";
    btn.innerHTML = `<svg width="14" height="14" viewBox="0 0 24 24" fill="currentColor"><rect x="6" y="6" width="12" height="12" rx="2"/></svg>`;
  } else {
    btn.className = "send-btn";
    btn.title = busy ? (mode === "queue" ? "Поставить в очередь" : "Прервать и отправить") : "Отправить (Enter)";
    btn.innerHTML = `<svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2"><line x1="22" y1="2" x2="11" y2="13"/><polygon points="22 2 15 22 11 13 2 9 22 2"/></svg>`;
  }
}

/* ==================== SEND & CHAT-BOUND STREAMING ==================== */
function composeUserModelContent(text, atts) {
  if (!atts || !atts.length) return text;
  let block = "";
  for (const a of atts) {
    block += `[Файл: ${a.name}]\n\`\`\`${a.ext || ""}\n${a.content}\n\`\`\`\n\n`;
  }
  return block + text;
}

function estimateTokens(str) { return Math.ceil((str || "").length / 3.4); }

function autoResize(el) { el.style.height = "auto"; el.style.height = Math.min(el.scrollHeight, 180) + "px"; }
function onInputKey(e) {
  if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); handleSendAction(); }
}
function onSendOrStop() {
  const chat = getActiveChat();
  if (activeJobs[chat.id] && appState.settings.sendWhileBusy === "wait") {
    activeJobs[chat.id].abortCtrl.abort();
    return;
  }
  handleSendAction();
}

function handleSendAction() {
  hideError();
  const inp = document.getElementById("chat_input");
  const text = inp.value.trim();
  if (!text && !draftAttachments.length) return;

  const chat = getActiveChat();
  const busy = !!activeJobs[chat.id];
  const mode = appState.settings.sendWhileBusy;

  if (busy && mode === "wait") {
    showError("Дождитесь завершения текущего ответа (или переключите режим отправки в «Настройках чата»).");
    return;
  }

  // Context overflow check BEFORE clearing draft
  const candidateContent = composeUserModelContent(text, draftAttachments);
  let estTotal = estimateTokens(appState.settings.systemPrompt) + estimateTokens(candidateContent);
  for (const m of chat.messages) estTotal += estimateTokens(m.content || "");
  const maxCtx = serverState.context_size || 16384;
  if (estTotal > maxCtx * 0.98) {
    showError(`Превышен лимит контекста (${fmtNum(estTotal)} > ${fmtNum(maxCtx)} tok). Уменьшите вложения или переключите пресет на 128K / 256K.`);
    return;
  }

  const payloadDraft = { text, attachments: draftAttachments.slice() };
  inp.value = "";
  inp.style.height = "auto";
  draftAttachments = [];
  renderDraftAttachments();

  if (busy && mode === "queue") {
    if (!queuedByChat[chat.id]) queuedByChat[chat.id] = [];
    queuedByChat[chat.id].push(payloadDraft);
    updateQueueBanner();
    return;
  }
  if (busy && mode === "interrupt") {
    activeJobs[chat.id].abortCtrl.abort();
    delete activeJobs[chat.id];
  }

  enqueueAndStart(chat.id, payloadDraft);
}

function enqueueAndStart(chatId, draft) {
  const chat = getChatById(chatId);
  if (!chat) return;
  const fullContent = composeUserModelContent(draft.text, draft.attachments);
  chat.rewindSnapshot = null;
  chat.messages.push({
    role: "user",
    displayText: draft.text,
    content: fullContent,
    attachments: draft.attachments.map(a => ({ name: a.name, ext: a.ext, size: a.size }))
  });
  if (chat.messages.length === 1) {
    const baseTitle = draft.text || (draft.attachments[0]?.name || "Новый чат");
    chat.title = baseTitle.slice(0, 42) + (baseTitle.length > 42 ? "…" : "");
  }
  saveState();
  renderSidebar();
  if (appState.activeChatId === chatId) {
    renderActiveChat();
    scrollToBottom(true);
  }
  runGenerationForChat(chatId);
}

function buildMessagesForApi(chat) {
  const s = appState.settings;
  const out = [];
  let sys = (s.systemPrompt || "").trim();
  if (s.toolsEnabled) {
    const hasWs = !!(s.workspaceDir && s.workspaceDir.trim());
    const toolHint = hasWs
      ? `You have access to agent tools: check_code, run_code, web_search, fetch_url, system_info, and workspace tools (list_files, read_file, write_file, edit_file, run_shell) inside workspace "${s.workspaceDir.trim()}". Only create or modify files when the user asks to work on files in the workspace; otherwise present your answer directly in chat.`
      : "You have access to sandbox and research tools: check_code, run_code, web_search, fetch_url, system_info. No workspace folder is specified, so do NOT try to create or save files on disk. Use check_code or run_code to verify and test your code in the temporary sandbox, and ALWAYS write the complete source code and explanation directly in your chat message.";
    sys = sys ? (sys + "\n\n" + toolHint) : toolHint;
  }
  if (sys) out.push({ role: "system", content: sys });

  for (const m of chat.messages) {
    if (m.streaming) continue;
    if (m.role === "user") {
      out.push({ role: "user", content: m.content });
    } else if (m.role === "assistant") {
      const msgObj = { role: "assistant", content: m.content || "" };
      if (s.includePrevReasoning && m.thinking) {
        msgObj.reasoning_content = m.thinking;
      }
      out.push(msgObj);
    }
  }
  return out;
}

function resolveToolApproval(approvalId, decision) {
  const entry = pendingApprovals[approvalId];
  if (!entry) return;
  delete pendingApprovals[approvalId];
  entry.resolve(decision);
}

function waitForToolApproval(approvalId, signal) {
  return new Promise(resolve => {
    pendingApprovals[approvalId] = { resolve };
    if (signal) {
      signal.addEventListener("abort", () => {
        if (pendingApprovals[approvalId]) {
          delete pendingApprovals[approvalId];
          resolve("abort");
        }
      }, { once: true });
    }
  });
}

function formatToolArgsPreview(name, args) {
  if (!args || typeof args !== "object") return "";
  if (name === "check_code" || name === "run_code") return args.code || "";
  if (name === "run_shell") return "$ " + (args.command || "");
  if (name === "web_search") return args.query || "";
  if (name === "fetch_url") return args.url || "";
  if (name === "read_file" || name === "list_files") return JSON.stringify(args, null, 2);
  if (name === "write_file") return `path: ${args.path}\n\n${(args.content || "").slice(0, 1200)}`;
  if (name === "edit_file") return `path: ${args.path}\n--- target ---\n${args.target || ""}\n+++ replacement +++\n${args.replacement || ""}`;
  return JSON.stringify(args, null, 2);
}

function formatToolBadge(name, args) {
  if (!args) return "";
  if (args.language) return args.language;
  if (args.path) return args.path;
  if (name === "run_shell") return "shell";
  if (name === "web_search") return "web";
  if (name === "fetch_url") return "http";
  if (name === "system_info") return "host";
  return "";
}

async function executeAgentTool(name, args) {
  const s = appState.settings;
  const baseUrl = (s.toolTarget === "worker" && s.workerUrl) ? s.workerUrl.replace(/\/+$/, "") : "";
  const r = await fetch(baseUrl + "/api/tools/execute", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({
      tool: name,
      arguments: args || {},
      workspace_dir: (s.workspaceDir || "").trim()
    })
  });
  return await r.json();
}

async function runGenerationForChat(chatId) {
  const chat = getChatById(chatId);
  if (!chat) return;

  const ctrl = new AbortController();
  activeJobs[chatId] = { abortCtrl: ctrl };
  renderSidebar();
  if (appState.activeChatId === chatId) updateSendBtnUI();

  const assistantMsg = { role: "assistant", content: "", thinking: "", thinkMeta: "", toolCards: [], meta: "", streaming: true };
  chat.messages.push(assistantMsg);
  if (appState.activeChatId === chatId) { renderActiveChat(); scrollToBottom(false); }

  const tStartAll = performance.now();
  let totalToolCalls = 0;
  let lastPP = 0, lastTG = 0, lastPrompt = 0, lastOut = 0;
  const s = appState.settings;
  const apiMessages = buildMessagesForApi(chat);

  try {
    let skipEffortFallback = false;
    for (let round = 0; round < 10; round++) {
      const hasWs = !!(s.workspaceDir && s.workspaceDir.trim());
      const activeToolSchemas = hasWs ? [...AGENT_TOOLS_BASE, ...AGENT_TOOLS_WORKSPACE] : AGENT_TOOLS_BASE;
      const payload = {
        model: "local-model",
        messages: apiMessages,
        temperature: Number(s.temperature),
        top_p: Number(s.topP),
        top_k: parseInt(s.topK, 10),
        stream: true,
        stream_options: { include_usage: true },
        timings_per_token: true,
        chat_template_kwargs: { enable_thinking: s.thinkMode !== "off" }
      };
      if (s.thinkMode === "off") {
        payload.reasoning_budget_tokens = 0;
      } else {
        if (!skipEffortFallback && (s.thinkMode === "low" || s.thinkMode === "high" || s.thinkMode === "xhigh")) {
          payload.reasoning_effort = s.thinkMode;
        }
        if (s.thinkBudget > 0) payload.reasoning_budget_tokens = s.thinkBudget;
      }
      if (s.maxTokens !== "" && !isNaN(parseInt(s.maxTokens, 10))) {
        payload.max_tokens = parseInt(s.maxTokens, 10);
      }
      if (s.seed !== "" && !isNaN(parseInt(s.seed, 10))) {
        payload.seed = parseInt(s.seed, 10);
      }
      if (s.toolsEnabled) {
        payload.tools = activeToolSchemas;
        payload.tool_choice = "auto";
      }

      const resp = await fetch("/api/chat", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
        signal: ctrl.signal
      });
      if (!resp.ok) {
        assistantMsg.content = "Ошибка: " + (await resp.text());
        break;
      }

      const reader = resp.body.getReader();
      const dec = new TextDecoder();
      let buf = "";
      let roundText = "";
      let thinkToks = 0;
      let tThinkStart = 0;
      let lastPaint = 0;
      let streamError = null;
      let retryWithoutEffort = false;
      const toolCallsMap = {};

      const repaintIfActive = (force) => {
        if (appState.activeChatId !== chatId) return;
        const now = performance.now();
        if (!force && now - lastPaint < 50) return;
        lastPaint = now;
        renderActiveChat();
        scrollToBottom(false);
      };

      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        buf += dec.decode(value, { stream: true });
        const lines = buf.split("\n");
        buf = lines.pop() || "";

        for (const line of lines) {
          const st = line.trim();
          if (!st.startsWith("data:")) continue;
          const dataStr = st.slice(5).trim();
          if (dataStr === "[DONE]") continue;
          let j;
          try { j = JSON.parse(dataStr); } catch { continue; }

          if (j.error) {
            const errMsg = (typeof j.error === "string") ? j.error : (j.error.message || JSON.stringify(j.error));
            if (payload.reasoning_effort && errMsg.includes("reasoning_effort") && !skipEffortFallback) {
              skipEffortFallback = true;
              retryWithoutEffort = true;
            } else {
              streamError = errMsg;
            }
            break;
          }

          if (j.usage) {
            lastPrompt = j.usage.prompt_tokens || lastPrompt;
            lastOut = j.usage.completion_tokens || lastOut;
            chat.usage = { prompt: lastPrompt, output: lastOut, total: j.usage.total_tokens || (lastPrompt + lastOut) };
            if (appState.activeChatId === chatId) updateContextUI();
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
            assistantMsg.thinking += d.reasoning_content;
            assistantMsg.thinkMeta = `${thinkToks} tok · ${((performance.now() - tThinkStart)/1000).toFixed(1)}s`;
            repaintIfActive(false);
          }
          if (d.content) {
            roundText += d.content;
            assistantMsg.content += d.content;
            repaintIfActive(false);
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
        if (streamError || retryWithoutEffort) break;
      }
      if (!streamError && !retryWithoutEffort && buf.trim().startsWith("{")) {
        try {
          const rem = JSON.parse(buf.trim());
          if (rem.error) streamError = (typeof rem.error === "string") ? rem.error : (rem.error.message || JSON.stringify(rem.error));
        } catch {}
      }
      if (retryWithoutEffort) {
        round--;
        continue;
      }
      if (streamError) {
        assistantMsg.content += (assistantMsg.content ? "\n\n" : "") + "Ошибка сервера: " + streamError;
        repaintIfActive(true);
        break;
      }
      repaintIfActive(true);

      const toolCalls = Object.values(toolCallsMap);
      if (!toolCalls.length) break;

      apiMessages.push({ role: "assistant", content: roundText || null, tool_calls: toolCalls });

      for (const tc of toolCalls) {
        totalToolCalls++;
        let parsedArgs = {};
        try { parsedArgs = JSON.parse(tc.function.arguments || "{}"); } catch {}
        const approvalId = uid();
        const targetLbl = (s.toolTarget === "worker") ? `Этот ПК (${s.workerUrl || "127.0.0.1:8091"})` : "Сервер";
        const autoApproved = !s.confirmTools || (chatApprovedTools[chatId] && chatApprovedTools[chatId].has(tc.function.name));

        const cardState = {
          id: approvalId,
          name: tc.function.name,
          badge: formatToolBadge(tc.function.name, parsedArgs),
          target: targetLbl,
          code: formatToolArgsPreview(tc.function.name, parsedArgs),
          status: autoApproved ? "run" : "confirm",
          ms: 0,
          result: autoApproved ? "Выполнение..." : ""
        };
        assistantMsg.toolCards.push(cardState);
        repaintIfActive(true);

        if (!autoApproved) {
          const decision = await waitForToolApproval(approvalId, ctrl.signal);
          if (decision === "abort") {
            cardState.status = "err";
            cardState.result = "Остановлено пользователем";
            repaintIfActive(true);
            throw Object.assign(new Error("Aborted"), { name: "AbortError" });
          }
          if (decision === "deny") {
            cardState.status = "err";
            cardState.result = "Отклонено пользователем";
            repaintIfActive(true);
            apiMessages.push({
              role: "tool",
              tool_call_id: tc.id,
              name: tc.function.name,
              content: JSON.stringify({ ok: false, error: "User declined tool execution" })
            });
            continue;
          }
          if (decision === "always") {
            if (!chatApprovedTools[chatId]) chatApprovedTools[chatId] = new Set();
            chatApprovedTools[chatId].add(tc.function.name);
          }
          cardState.status = "run";
          cardState.result = "Выполнение...";
          repaintIfActive(true);
        }

        let toolRes;
        try { toolRes = await executeAgentTool(tc.function.name, parsedArgs); }
        catch (err) { toolRes = { ok: false, output: "Ошибка подключения к исполнителю инструментов: " + String(err), duration_ms: 0 }; }

        cardState.status = toolRes.ok ? "ok" : "err";
        cardState.ms = toolRes.duration_ms || 0;
        cardState.result = (toolRes.checker ? `[${toolRes.checker}]\n` : "") + (toolRes.output || "");
        repaintIfActive(true);

        apiMessages.push({ role: "tool", tool_call_id: tc.id, name: tc.function.name, content: JSON.stringify(toolRes) });
      }
    }

    const dur = (performance.now() - tStartAll) / 1000;
    assistantMsg.meta = `${lastTG > 0 ? lastTG.toFixed(1) + " tok/s · " : ""}${lastOut} tok · ${dur.toFixed(1)}s` + (totalToolCalls ? ` · tools: ${totalToolCalls}` : "");
    addRecentReq({ time: new Date().toTimeString().slice(0,8), status: "Done", ok: true, prompt: lastPrompt, output: lastOut, pp: lastPP, tg: lastTG, tools: totalToolCalls, dur });

    // Auto-generate concise chat title from AI after the first assistant answer
    if (!chat.titleGenerated && !chat.titleManual && assistantMsg.content) {
      chat.titleGenerated = true;
      autoTitleChat(chat.id);
    }
  } catch (e) {
    if (e.name !== "AbortError") {
      assistantMsg.content += (assistantMsg.content ? "\n\n" : "") + "Ошибка: " + e.message;
    } else {
      assistantMsg.meta = "Остановлено пользователем";
    }
  } finally {
    assistantMsg.streaming = false;
    delete activeJobs[chatId];
    saveState();
    renderSidebar();
    if (appState.activeChatId === chatId) { renderActiveChat(); }

    // Drain queued message in the same chat if any
    const q = queuedByChat[chatId];
    if (q && q.length) {
      const nextDraft = q.shift();
      if (appState.activeChatId === chatId) updateQueueBanner();
      enqueueAndStart(chatId, nextDraft);
    }
  }
}

async function autoTitleChat(chatId) {
  const chat = getChatById(chatId);
  if (!chat || chat.titleManual) return;
  const uMsg = chat.messages.find(m => m.role === "user");
  const aMsg = chat.messages.find(m => m.role === "assistant" && m.content);
  if (!uMsg || !aMsg) return;
  const uTxt = (uMsg.displayText || uMsg.content || "").slice(0, 260);
  const aTxt = (aMsg.content || "").slice(0, 320);
  try {
    const resp = await fetch("/api/chat", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({
        model: "local-model",
        messages: [
          { role: "system", content: "Ты придумываешь короткие названия для чатов. Ответь ТОЛЬКО названием из 2-5 слов на языке диалога, без кавычек, без точки в конце, без пояснений." },
          { role: "user", content: `Пользователь: ${uTxt}\nАссистент: ${aTxt}` }
        ],
        temperature: 0.3,
        max_tokens: 24,
        stream: true,
        reasoning_budget_tokens: 0,
        chat_template_kwargs: { enable_thinking: false }
      })
    });
    if (!resp.ok) return;
    const reader = resp.body.getReader();
    const dec = new TextDecoder();
    let buf = "", title = "";
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      buf += dec.decode(value, { stream: true });
      const lines = buf.split("\n");
      buf = lines.pop() || "";
      for (const line of lines) {
        const st = line.trim();
        if (!st.startsWith("data:")) continue;
        const dStr = st.slice(5).trim();
        if (dStr === "[DONE]") continue;
        try {
          const j = JSON.parse(dStr);
          const tok = j.choices?.[0]?.delta?.content;
          if (tok) title += tok;
        } catch {}
      }
    }
    title = title.replace(/^["«'`*\s]+|["»'`*.\s]+$/g, "").split("\n")[0].trim();
    if (title && !chat.titleManual) {
      chat.title = title.slice(0, 56);
      saveState();
      renderSidebar();
    }
  } catch {}
}

/* ==================== CONTEXT & TELEMETRY ==================== */
function updateContextUI() {
  const chat = getActiveChat();
  const maxCtx = serverState.context_size || 16384;
  const used = (chat.usage && chat.usage.total) ? chat.usage.total : 0;
  const pct = Math.min(100, (used / maxCtx) * 100);
  const color = pct > 90 ? "var(--red)" : pct > 70 ? "var(--amber)" : "var(--accent)";

  document.getElementById("ctx_mini_txt").textContent = `${fmtNum(used)} / ${fmtCtx(maxCtx)} tok (${pct.toFixed(1)}%)`;
  const fill = document.getElementById("ctx_mini_fill");
  fill.style.width = pct.toFixed(1) + "%";
  fill.style.background = color;

  const arc = document.getElementById("donut_arc");
  arc.style.strokeDashoffset = (289 * (1 - pct / 100)).toFixed(1);
  arc.style.stroke = color;
  document.getElementById("donut_pct").textContent = Math.round(pct) + "%";
  document.getElementById("donut_sub").textContent = `${fmtNum(used)} / ${fmtCtx(maxCtx)}`;
  document.getElementById("donut_ctx_max").textContent = fmtCtx(maxCtx);
  document.getElementById("kv_prompt").textContent = fmtNum(chat.usage?.prompt || 0);
  document.getElementById("kv_output").textContent = fmtNum(chat.usage?.output || 0);
  document.getElementById("kv_free").textContent = fmtNum(Math.max(0, maxCtx - used));
}

function renderSparkline(svgId, arr, maxVal, color) {
  const el = document.getElementById(svgId);
  if (!el || arr.length < 2) return;
  const w = 120, h = 28;
  const hi = Math.max(maxVal || 1, ...arr, 1);
  const pts = arr.map((v, i) => `${((i/(arr.length-1))*w).toFixed(1)},${(h-2-(Math.min(v,hi)/hi)*(h-5)).toFixed(1)}`).join(" ");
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
    if (profiles.length && !selectedProfile) selectProfile(profiles[0].profile_key);
  } catch (e) {}
}

function selectProfile(key) {
  selectedProfile = key;
  document.querySelectorAll("#preset_seg .seg-btn").forEach(b => b.classList.toggle("active", b.dataset.key === key));
  const p = profiles.find(x => x.profile_key === key);
  if (p) { serverState.context_size = p.context_size; updateContextUI(); }
}

async function toggleServer() {
  const btn = document.getElementById("srv_btn");
  btn.disabled = true;
  try {
    if (serverState.running) await fetch("/api/server/stop", { method: "POST" });
    else if (selectedProfile) {
      await fetch("/api/server/start", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ profile_key: selectedProfile }) });
    }
  } finally { btn.disabled = false; }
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
  const anyGen = Object.keys(activeJobs).length > 0;
  const pill = document.getElementById("srv_pill");
  const txt = document.getElementById("srv_txt");
  const btn = document.getElementById("srv_btn");

  pill.className = "status-pill";
  let stId = "st_off";
  if (!srv.running) { txt.textContent = "Offline"; btn.textContent = "Запустить"; btn.className = "btn primary"; serverState.ready = false; }
  else if (anyGen) { pill.classList.add("gen"); txt.textContent = "Generating"; btn.textContent = "Unload"; btn.className = "btn danger"; stId = "st_gen"; }
  else if (serverState.ready) { pill.classList.add("ready"); txt.textContent = "Idle"; btn.textContent = "Unload"; btn.className = "btn danger"; stId = "st_idle"; }
  else { pill.classList.add("loading"); txt.textContent = "Loading..."; btn.textContent = "Stop"; btn.className = "btn danger"; stId = "st_loading"; }
  ["st_idle","st_loading","st_gen","st_off"].forEach(id => document.getElementById(id).classList.toggle("on", id === stId));

  const modelBase = srv.model_path ? srv.model_path.split("/").pop().replace(/-00001-of-\d+\.gguf$/,"") : "Не загружена";
  serverState.model_name = modelBase;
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
  document.getElementById("ab_url").textContent = `${location.origin}/v1`;
  document.getElementById("ab_direct_url").textContent = `http://${host}:${srv.port || 8081}/v1`;
  document.getElementById("ab_tool_url").textContent = `${location.origin}/api/tools/check_code`;
}

async function pollHealth() {
  if (!serverState.running) { serverState.ready = false; return; }
  try { serverState.ready = ((await fetch("/api/server/health")).status === 200); }
  catch { serverState.ready = false; }
}
setInterval(pollHealth, 2000);

function renderMetrics(m) {
  if (m.server) updateServerControls(m.server);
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
    cores.forEach((v, i) => { const el = document.getElementById("cb_" + i); if (el) el.style.height = Math.max(4, Math.min(100, Math.round(v))) + "%"; });
  }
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

  const gpus = m.gpus || [];
  const gWrap = document.getElementById("gpu_cards");
  if (gpus.length) {
    document.getElementById("ab_gpu").textContent = gpus.map(g => `${g.name} (${(g.vram_total_mib/1024).toFixed(0)} GB, PCIe Gen${g.pcie_gen} x${g.pcie_width})`).join(" + ");
    if (gWrap.dataset.count !== String(gpus.length)) {
      gWrap.dataset.count = String(gpus.length);
      gWrap.innerHTML = gpus.map((g, i) => `
        <div class="mcard"><div class="mcard-head"><span>GPU ${i} Load</span><span>${escHtml(g.name.replace("NVIDIA GeForce ",""))}</span></div><div class="mcard-val" id="g_util_${i}">0 <small>%</small></div><svg class="spark" id="sp_gutil_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg></div>
        <div class="mcard"><div class="mcard-head"><span>GPU ${i} VRAM</span><span id="g_vram_pct_${i}">0%</span></div><div class="mcard-val" id="g_vram_${i}">0 <small>GB</small></div><div class="bar-track"><div class="bar-fill" id="g_vbar_${i}"></div></div><div class="mcard-sub" id="g_vsub_${i}">Free: —</div></div>
        <div class="mcard"><div class="mcard-head"><span>GPU ${i} Temp & Power</span><span id="g_pwr_${i}">— W</span></div><div class="mcard-val" id="g_temp_${i}">— <small>°C</small></div><svg class="spark" id="sp_gtemp_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg></div>
        <div class="mcard"><div class="mcard-head"><span>GPU ${i} PCIe</span><span>Gen${g.pcie_gen} x${g.pcie_width}</span></div><div class="mcard-val" id="g_pcie_${i}">0.0 <small>MB/s</small></div><svg class="spark" id="sp_gpcie_${i}" viewBox="0 0 120 28" preserveAspectRatio="none"></svg><div class="mcard-sub" id="g_pcie_sub_${i}">TX 0 · RX 0 MB/s</div></div>
      `).join("");
    }
    gpus.forEach((g, i) => {
      if (!gpuHist[i]) gpuHist[i] = { u: [], t: [], p: [] };
      const u = g.gpu_util_percent || 0, t = g.temperature_c || 0, tx = (g.pcie_tx_kbps || 0) / 1024, rx = (g.pcie_rx_kbps || 0) / 1024, pcieTot = tx + rx;
      gpuHist[i].u.push(u); if (gpuHist[i].u.length > 45) gpuHist[i].u.shift();
      gpuHist[i].t.push(t); if (gpuHist[i].t.length > 45) gpuHist[i].t.shift();
      gpuHist[i].p.push(pcieTot); if (gpuHist[i].p.length > 45) gpuHist[i].p.shift();
      document.getElementById(`g_util_${i}`).innerHTML = `${u} <small>%</small>`;
      renderSparkline(`sp_gutil_${i}`, gpuHist[i].u, 100, "#22c55e");
      const vUsed = (g.vram_used_mib || 0) / 1024, vTot = (g.vram_total_mib || 1) / 1024, vPct = Math.min(100, (vUsed / vTot) * 100);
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
    const j = await (await fetch("/api/server/logs")).json();
    const box = document.getElementById("log_box");
    box.textContent = j.logs || "(пусто)";
    box.scrollTop = box.scrollHeight;
  } catch {}
}
setInterval(refreshLogs, 2500);
async function copyText(id, btn) {
  const el = document.getElementById(id);
  const txt = el ? el.textContent.trim() : "";
  if (!txt || txt === "—") return;
  let copied = false;
  if (navigator.clipboard && window.isSecureContext) {
    try { await navigator.clipboard.writeText(txt); copied = true; } catch {}
  }
  if (!copied) {
    const ta = document.createElement("textarea");
    ta.value = txt;
    ta.setAttribute("readonly", "");
    ta.style.position = "fixed";
    ta.style.left = "-9999px";
    document.body.appendChild(ta);
    ta.select();
    try { copied = document.execCommand("copy"); } catch {}
    document.body.removeChild(ta);
  }
  if (btn && copied) {
    const prev = btn.textContent;
    btn.textContent = "✓ Скопировано";
    btn.style.borderColor = "var(--accent)";
    btn.style.color = "var(--accent-hi)";
    setTimeout(() => {
      btn.textContent = prev;
      btn.style.borderColor = "";
      btn.style.color = "";
    }, 1500);
  }
}

function addRecentReq(rec) {
  recentReqs.unshift(rec);
  if (recentReqs.length > 20) recentReqs.pop();
  document.getElementById("req_tbody").innerHTML = recentReqs.map(r => `
    <tr>
      <td>${r.time}</td>
      <td style="color:${r.ok ? "var(--accent-hi)" : "var(--red)"}">● ${r.status}</td>
      <td class="hi">${r.prompt}</td><td class="hi">${r.output}</td>
      <td>${r.pp > 0 ? r.pp.toFixed(1) + " t/s" : "—"}</td>
      <td class="hi">${r.tg > 0 ? r.tg.toFixed(1) + " t/s" : "—"}</td>
      <td>${r.tools || 0}</td><td>${r.dur.toFixed(1)}s</td>
    </tr>
  `).join("");
}

loadState();
syncSettingsUI();
renderSidebar();
renderActiveChat();
loadProfiles();
{
  const host = location.hostname || "127.0.0.1";
  document.getElementById("ab_url").textContent = `${location.origin}/v1`;
  document.getElementById("ab_direct_url").textContent = `http://${host}:8081/v1`;
  document.getElementById("ab_tool_url").textContent = `${location.origin}/api/tools/check_code`;
}
syncApiDefaultsDebounced();
connectStream();
</script>
</body>
</html>
)HTML";

inline std::string build_dashboard_html() {
    std::string s;
    s.reserve(45000);
    s.append(kDashboardHtmlPart1);
    s.append(kDashboardHtmlPart2);
    return s;
}

} // namespace engine::api
