#include "engine/api/MonitorServer.hpp"
#include "engine/optimizer/AutoTuner.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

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
<title>Troxl Monitor</title>
<style>
:root{--bg:#0d1117;--card:#161b22;--border:#30363d;--fg:#e6edf3;--muted:#8b949e;--accent:#58a6ff;--ok:#3fb950;--warn:#d29922;--bad:#f85149;--smt:#6e7681}
*{box-sizing:border-box}
body{margin:0;padding:16px;background:var(--bg);color:var(--fg);font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,monospace}
h1{margin:0 0 12px;font-size:18px;display:flex;align-items:center;gap:10px}
.dot{width:10px;height:10px;border-radius:50%;background:var(--bad);display:inline-block}
.dot.on{background:var(--ok)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(320px,1fr));gap:12px}
.card{background:var(--card);border:1px solid var(--border);border-radius:8px;padding:14px}
.card h2{margin:0 0 10px;font-size:14px;color:var(--accent);text-transform:uppercase;letter-spacing:.5px}
.row{display:flex;justify-content:space-between;margin:4px 0}
.muted{color:var(--muted)}
.bar{height:8px;background:#21262d;border-radius:4px;overflow:hidden;margin:4px 0 8px}
.fill{height:100%;background:var(--accent);transition:width .25s}
.fill.ok{background:var(--ok)}.fill.warn{background:var(--warn)}.fill.bad{background:var(--bad)}.fill.smt{background:var(--smt)}
.cores{display:grid;grid-template-columns:repeat(auto-fill,minmax(90px,1fr));gap:6px;margin-top:8px}
.core{background:#0d1117;border:1px solid var(--border);border-radius:5px;padding:5px 7px;font-size:12px}
.core.smt{opacity:.75;border-style:dashed}
select,button{background:#21262d;color:var(--fg);border:1px solid var(--border);border-radius:5px;padding:6px 10px;font:inherit}
button{cursor:pointer}
button.primary{background:#238636;border-color:#2ea043}
button.danger{background:#da3633;border-color:#f85149}
button:disabled{opacity:.45;cursor:not-allowed}
.controls{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-bottom:10px}
pre{margin:8px 0 0;padding:10px;background:#010409;border:1px solid var(--border);border-radius:6px;max-height:220px;overflow:auto;font-size:12px;white-space:pre-wrap;color:#c9d1d9}
</style>
</head>
<body>
<h1><span id="conn" class="dot"></span>Troxl Monitor <span id="ts" class="muted" style="font-size:12px;font-weight:normal"></span></h1>
<div class="grid">
  <div class="card">
    <h2>GPUs (NVML)</h2>
    <div id="gpus" class="muted">Ожидание данных...</div>
  </div>
  <div class="card">
    <h2>CPU &amp; Memory</h2>
    <div id="cpu_summary" class="muted">Ожидание данных...</div>
    <div id="cores" class="cores"></div>
  </div>
</div>
<div class="card" style="margin-top:12px">
  <h2>llama-server (Управление профилями)</h2>
  <div class="controls">
    <select id="profile_select" style="min-width:260px"></select>
    <button id="btn_start" class="primary" onclick="startSrv()">Start</button>
    <button id="btn_stop" class="danger" onclick="stopSrv()">Stop</button>
    <button onclick="refreshLogs()">Logs</button>
    <span id="srv_status" class="muted"></span>
  </div>
  <pre id="logs">(лог пуст)</pre>
</div>
<script>
function barClass(p){return p>88?'bad':p>65?'warn':'ok'}
function render(d){
  document.getElementById('ts').textContent=new Date(d.timestamp_ms).toLocaleTimeString();
  const gEl=document.getElementById('gpus');
  if(!d.gpus||!d.gpus.length){gEl.innerHTML='<div class="muted">CUDA/NVML GPU не обнаружены</div>'}
  else{
    gEl.innerHTML=d.gpus.map(g=>{
      const vp=g.vram_total_mib?Math.round(100*g.vram_used_mib/g.vram_total_mib):0;
      return `<div style="margin-bottom:10px">
        <div class="row"><strong>[GPU ${g.index}] ${g.name}</strong><span>${g.temp_c}°C · ${g.power_w}/${g.power_limit_w}W</span></div>
        <div class="row muted"><span>VRAM: ${g.vram_used_mib} / ${g.vram_total_mib} MiB (${vp}%)</span><span>SM ${g.gpu_util_pct}% · Mem ${g.mem_util_pct}%</span></div>
        <div class="bar"><div class="fill ${barClass(vp)}" style="width:${vp}%"></div></div>
        <div class="row muted"><span>PCIe Gen${g.pcie_gen} x${g.pcie_width}</span><span>Rx ${g.pcie_rx_mbs} MB/s · Tx ${g.pcie_tx_mbs} MB/s</span></div>
        <div class="row muted"><span>Clocks</span><span>SM ${g.sm_clock_mhz} MHz · Mem ${g.mem_clock_mhz} MHz</span></div>
      </div>`;
    }).join('');
  }
  const m=d.memory||{};
  const rp=m.ram_total_mib?Math.round(100*m.ram_used_mib/m.ram_total_mib):0;
  document.getElementById('cpu_summary').innerHTML=`
    <div class="row"><strong>${d.cpu.model||'CPU'}</strong><span>Total ${d.cpu.total_pct}%</span></div>
    <div class="row muted"><span>RAM: ${(m.ram_used_mib/1024).toFixed(1)} / ${(m.ram_total_mib/1024).toFixed(1)} GiB (${rp}%)</span><span>Swap: ${m.swap_used_mib} / ${m.swap_total_mib} MiB</span></div>
    <div class="bar"><div class="fill ${barClass(rp)}" style="width:${rp}%"></div></div>`;
  document.getElementById('cores').innerHTML=(d.cpu.cores||[]).map(c=>`
    <div class="core ${c.physical?'':'smt'}">
      <div class="row"><span>cpu${c.id}${c.physical?'':' (SMT)'}</span><span>${c.usage_pct}%</span></div>
      <div class="bar" style="height:5px;margin:3px 0 0"><div class="fill ${c.physical?barClass(c.usage_pct):'smt'}" style="width:${c.usage_pct}%"></div></div>
    </div>`).join('');
  const s=d.server||{};
  document.getElementById('btn_start').disabled=!!s.running;
  document.getElementById('btn_stop').disabled=!s.running;
  document.getElementById('srv_status').textContent=s.running
    ?`RUNNING (pid ${s.pid}, port ${s.port}, profile: ${s.profile_key})`:'STOPPED';
}
async function loadProfiles(){
  const r=await fetch('/api/profiles');const list=await r.json();
  const sel=document.getElementById('profile_select');
  sel.innerHTML=list.length
    ?list.map(p=>`<option value="${p.profile_key}">${p.profile_key} (${p.warm_decode_tok_s} tok/s, ctx ${p.context_size})</option>`).join('')
    :'<option value="">(нет сохранённых профилей — запустите engine tune)</option>';
}
async function startSrv(){
  const key=document.getElementById('profile_select').value;
  if(!key)return;
  await fetch('/api/server/start',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({profile_key:key})});
  setTimeout(refreshLogs,1000);
}
async function stopSrv(){
  await fetch('/api/server/stop',{method:'POST'});
  setTimeout(refreshLogs,500);
}
async function refreshLogs(){
  const r=await fetch('/api/server/logs');const j=await r.json();
  document.getElementById('logs').textContent=j.logs||'(лог пуст)';
}
loadProfiles();refreshLogs();
const es=new EventSource('/api/stream');
es.onopen=()=>document.getElementById('conn').classList.add('on');
es.onerror=()=>document.getElementById('conn').classList.remove('on');
es.onmessage=e=>{try{render(JSON.parse(e.data))}catch(_){}};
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
    nlohmann::json arr = nlohmann::json::array();
    std::error_code ec;
    if (!fs::exists(opts_.profiles_dir, ec)) {
        return arr;
    }
    for (const auto& entry : fs::directory_iterator(opts_.profiles_dir, ec)) {
        if (entry.path().extension() != ".json") {
            continue;
        }
        const std::string key = entry.path().stem().string();
        if (auto p = optimizer::AutoTuner::load_profile(opts_.profiles_dir, key)) {
            arr.push_back({
                {"profile_key", p->profile_key},
                {"model_arch", p->model_arch},
                {"context_size", p->context_size},
                {"goal", p->goal},
                {"warm_decode_tok_s", p->metrics.warm_decode_tok_s},
                {"vram_used_mib", p->metrics.vram_used_mib},
            });
        }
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

    svr.Get("/api/server/logs", [this](const httplib::Request&, httplib::Response& res) {
        nlohmann::json j = {{"logs", read_log_tail(40)}};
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

    spdlog::info("Troxl MonitorServer listening on http://{}:{} (zero background polling when idle)",
                 opts_.host, opts_.port);
    const bool ok = svr.listen(opts_.host, opts_.port);
    return ok ? 0 : 1;
}

} // namespace engine::api
