#include "engine/api/ToolExecutor.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace engine::api {

namespace {

struct ProcResult {
    bool ok = false;
    bool timed_out = false;
    int exit_code = -1;
    std::string output;
    std::int64_t duration_ms = 0;
};

ProcResult run_process_with_timeout(
    const std::string& shell_cmd,
    const std::string& cwd,
    int timeout_ms,
    const std::vector<std::pair<std::string, std::string>>& extra_env = {},
    std::size_t max_output_bytes = 16384) {
    ProcResult res;
#ifdef _WIN32
    (void) shell_cmd;
    (void) cwd;
    (void) timeout_ms;
    (void) extra_env;
    (void) max_output_bytes;
    res.output = "Process execution tools are only supported on Linux/macOS.";
    return res;
#else
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        res.output = "Failed to create pipe";
        return res;
    }

    const auto t0 = std::chrono::steady_clock::now();
    const pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        res.output = "fork() failed";
        return res;
    }

    if (pid == 0) {
        setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);

        if (!cwd.empty()) {
            if (chdir(cwd.c_str()) != 0) {
                _exit(126);
            }
        }
        for (const auto& [k, v] : extra_env) {
            setenv(k.c_str(), v.c_str(), 1);
        }

        const char* sh = (access("/bin/bash", X_OK) == 0) ? "/bin/bash" : "/bin/sh";
        const char* argv[] = {sh, "-c", shell_cmd.c_str(), nullptr};
        execv(sh, const_cast<char* const*>(argv));
        _exit(127);
    }

    close(pipefd[1]);
    const int flags = fcntl(pipefd[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
    }

    const auto deadline = t0 + std::chrono::milliseconds(timeout_ms);
    bool truncated = false;
    char buf[1024];

    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            res.timed_out = true;
            kill(-pid, SIGKILL);
            break;
        }
        const auto remain_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        struct pollfd pfd{};
        pfd.fd = pipefd[0];
        pfd.events = POLLIN;
        const int pr = poll(&pfd, 1, static_cast<int>(std::min<std::int64_t>(remain_ms, 200)));
        if (pr > 0) {
            const ssize_t n = read(pipefd[0], buf, sizeof(buf));
            if (n > 0) {
                if (res.output.size() < max_output_bytes) {
                    const std::size_t take = std::min(static_cast<std::size_t>(n), max_output_bytes - res.output.size());
                    res.output.append(buf, take);
                    if (take < static_cast<std::size_t>(n)) {
                        truncated = true;
                    }
                } else {
                    truncated = true;
                }
            } else if (n == 0) {
                break;
            }
        } else if (pr == 0) {
            int st = 0;
            if (waitpid(pid, &st, WNOHANG) == pid) {
                // Drain any remaining bytes
                ssize_t n = 0;
                while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
                    if (res.output.size() < max_output_bytes) {
                        const std::size_t take = std::min(static_cast<std::size_t>(n), max_output_bytes - res.output.size());
                        res.output.append(buf, take);
                    } else {
                        truncated = true;
                    }
                }
                res.exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
                res.ok = (res.exit_code == 0);
                close(pipefd[0]);
                res.duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count();
                if (truncated) {
                    res.output += "\n... [output truncated]";
                }
                return res;
            }
        }
    }

    close(pipefd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    res.duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    if (res.timed_out) {
        res.exit_code = 124;
        res.ok = false;
        res.output += "\n[Timed out after " + std::to_string(timeout_ms) + " ms]";
    } else {
        res.exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        res.ok = (res.exit_code == 0);
        if (truncated) {
            res.output += "\n... [output truncated]";
        }
    }
    return res;
#endif
}

std::string to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string make_unique_id() {
    static std::atomic<std::uint64_t> seq{0};
    const auto id = ++seq;
#ifdef _WIN32
    return std::to_string(id);
#else
    return std::to_string(getpid()) + "_" + std::to_string(id);
#endif
}

nlohmann::json exec_check_code(const nlohmann::json& args) {
    const std::string lang = to_lower_copy(args.value("language", "python"));
    const std::string code = args.value("code", "");
    if (code.empty() || code.size() > 256 * 1024) {
        return {{"ok", false}, {"output", "Invalid code size (empty or >256 KiB)"}, {"duration_ms", 0}};
    }

    std::string ext = ".txt";
    std::string checker;
    std::string cmd;

    if (lang == "python" || lang == "py") {
        ext = ".py";
        checker = "python3 -m py_compile";
        cmd = "python3 -m py_compile \"$TROXL_FILE\"";
    } else if (lang == "cpp" || lang == "c++" || lang == "cc" || lang == "cxx") {
        ext = ".cpp";
        checker = "g++ -fsyntax-only -std=c++20";
        cmd = "g++ -fsyntax-only -std=c++20 -Wall \"$TROXL_FILE\"";
    } else if (lang == "c") {
        ext = ".c";
        checker = "gcc -fsyntax-only";
        cmd = "gcc -fsyntax-only -Wall \"$TROXL_FILE\"";
    } else if (lang == "bash" || lang == "sh" || lang == "shell") {
        ext = ".sh";
        checker = "bash -n";
        cmd = "bash -n \"$TROXL_FILE\"";
    } else if (lang == "json") {
        ext = ".json";
        checker = "python3 -m json.tool";
        cmd = "python3 -m json.tool \"$TROXL_FILE\" >/dev/null";
    } else if (lang == "javascript" || lang == "js" || lang == "typescript" || lang == "ts") {
        ext = (lang == "typescript" || lang == "ts") ? ".ts" : ".js";
        checker = (lang == "typescript" || lang == "ts") ? "tsc / node --check" : "node --check";
        cmd =
            "if command -v node >/dev/null 2>&1; then node --check \"$TROXL_FILE\"; "
            "else python3 -c \"import sys; s=open(sys.argv[1]).read(); "
            "st=[]; pairs={')':'(',']':'[','}':'{'}; q=None; esc=False; ln=1\n"
            "for c in s:\n"
            "  if c=='\\n': ln+=1\n"
            "  if q:\n"
            "    if esc: esc=False\n"
            "    elif c=='\\\\': esc=True\n"
            "    elif c==q: q=None\n"
            "  else:\n"
            "    if c in '\\\"\\'`': q=c\n"
            "    elif c in '([{': st.append((c,ln))\n"
            "    elif c in ')]}':\n"
            "      if not st or st[-1][0]!=pairs[c]: print(f'Syntax error near line {ln}: unexpected {c}'); sys.exit(1)\n"
            "      st.pop()\n"
            "if q: print(f'Unterminated string literal ({q})'); sys.exit(1)\n"
            "if st: print(f'Unclosed {st[-1][0]} from line {st[-1][1]}'); sys.exit(1)\n"
            "print('Basic syntax/delimiter check passed (install nodejs for full V8 AST check)')\" \"$TROXL_FILE\"; fi";
    } else if (lang == "rust" || lang == "rs") {
        ext = ".rs";
        checker = "rustc --emit=metadata";
        cmd = "if command -v rustc >/dev/null 2>&1; then rustc --emit=metadata -o /dev/null \"$TROXL_FILE\"; else echo 'rustc is not installed on this host'; exit 127; fi";
    } else if (lang == "go") {
        ext = ".go";
        checker = "gofmt -e";
        cmd = "if command -v gofmt >/dev/null 2>&1; then gofmt -e \"$TROXL_FILE\" >/dev/null; else echo 'gofmt is not installed on this host'; exit 127; fi";
    } else if (lang == "html") {
        ext = ".html";
        checker = "python3 html.parser";
        cmd = "python3 -c \"import sys; from html.parser import HTMLParser; p=HTMLParser(); p.feed(open(sys.argv[1]).read()); p.close(); print('HTML parsed OK')\" \"$TROXL_FILE\"";
    } else {
        return {{"ok", false}, {"language", lang}, {"output", "Unsupported language: " + lang}, {"duration_ms", 0}};
    }

    const auto tmp_path = (std::filesystem::temp_directory_path() / ("troxl_check_" + make_unique_id() + ext)).string();
    {
        std::ofstream out(tmp_path, std::ios::binary);
        if (!out.is_open()) {
            return {{"ok", false}, {"output", "Failed to create temporary file"}, {"duration_ms", 0}};
        }
        out.write(code.data(), static_cast<std::streamsize>(code.size()));
    }

    const auto pr = run_process_with_timeout(cmd, "", 5000, {{"TROXL_FILE", tmp_path}});
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);

    std::string out_text = pr.output;
    if (pr.ok && out_text.empty()) {
        out_text = "Syntax & compilation check passed (0 errors).";
    }
    return {
        {"ok", pr.ok},
        {"exit_code", pr.exit_code},
        {"language", lang},
        {"checker", checker},
        {"output", out_text},
        {"duration_ms", pr.duration_ms},
    };
}

nlohmann::json exec_run_code(const nlohmann::json& args) {
    const std::string lang = to_lower_copy(args.value("language", "python"));
    const std::string code = args.value("code", "");
    if (code.empty() || code.size() > 256 * 1024) {
        return {{"ok", false}, {"output", "Invalid code size (empty or >256 KiB)"}, {"duration_ms", 0}};
    }

    const auto run_dir = std::filesystem::temp_directory_path() / ("troxl_run_" + make_unique_id());
    std::error_code ec;
    std::filesystem::create_directories(run_dir, ec);
    if (ec) {
        return {{"ok", false}, {"output", "Failed to create sandbox temp dir"}, {"duration_ms", 0}};
    }

    std::string filename;
    std::string cmd;
    if (lang == "python" || lang == "py") {
        filename = "main.py";
        cmd = "python3 main.py";
    } else if (lang == "javascript" || lang == "js") {
        filename = "main.js";
        cmd = "if command -v node >/dev/null 2>&1; then node main.js; else echo 'node is not installed on this host'; exit 127; fi";
    } else if (lang == "bash" || lang == "sh" || lang == "shell") {
        filename = "main.sh";
        cmd = "bash main.sh";
    } else if (lang == "cpp" || lang == "c++") {
        filename = "main.cpp";
        cmd = "g++ -std=c++20 -O2 main.cpp -o main_bin && ./main_bin";
    } else if (lang == "c") {
        filename = "main.c";
        cmd = "gcc -O2 main.c -o main_bin && ./main_bin";
    } else {
        std::filesystem::remove_all(run_dir, ec);
        return {{"ok", false}, {"language", lang}, {"output", "Unsupported language for run_code: " + lang}, {"duration_ms", 0}};
    }

    {
        std::ofstream out(run_dir / filename, std::ios::binary);
        out.write(code.data(), static_cast<std::streamsize>(code.size()));
    }

    const auto pr = run_process_with_timeout(cmd, run_dir.string(), 10000);
    std::filesystem::remove_all(run_dir, ec);

    return {
        {"ok", pr.ok},
        {"exit_code", pr.exit_code},
        {"timed_out", pr.timed_out},
        {"language", lang},
        {"output", pr.output.empty() && pr.ok ? "(no output)" : pr.output},
        {"duration_ms", pr.duration_ms},
    };
}

nlohmann::json exec_web_search(const nlohmann::json& args) {
    const std::string query = args.value("query", "");
    const int max_results = std::clamp(args.value("max_results", 5), 1, 10);
    if (query.empty()) {
        return {{"ok", false}, {"output", "Query is empty"}, {"duration_ms", 0}};
    }

    const std::string py_script = R"PY(
import os, re, html, urllib.request, urllib.parse
q = os.environ.get("TROXL_QUERY", "")
limit = int(os.environ.get("TROXL_LIMIT", "5"))
url = "https://html.duckduckgo.com/html/?q=" + urllib.parse.quote_plus(q)
req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 Chrome/120.0 Safari/537.36"})
with urllib.request.urlopen(req, timeout=7) as r:
    body = r.read().decode("utf-8", errors="replace")
links = re.findall(r'<a[^>]*class="result__a"[^>]*href="([^"]+)"[^>]*>(.*?)</a>', body, re.S)
snips = re.findall(r'class="result__snippet"[^>]*>(.*?)</(?:a|div|span)>', body, re.S)
def clean(s): return re.sub(r'\s+', ' ', html.unescape(re.sub(r'<[^>]+>', '', s))).strip()
if not links:
    print("No results found.")
for i, (href, title) in enumerate(links[:limit]):
    if "uddg=" in href:
        m = re.search(r'uddg=([^&]+)', href)
        if m: href = urllib.parse.unquote(m.group(1))
    sn = clean(snips[i]) if i < len(snips) else ""
    print(f"{i+1}. {clean(title)}\n   URL: {href}\n   {sn}\n")
)PY";

    const auto pr = run_process_with_timeout(
        "python3 -c \"$TROXL_PY\"",
        "",
        8000,
        {{"TROXL_QUERY", query}, {"TROXL_LIMIT", std::to_string(max_results)}, {"TROXL_PY", py_script}});

    return {
        {"ok", pr.ok},
        {"exit_code", pr.exit_code},
        {"query", query},
        {"output", pr.output},
        {"duration_ms", pr.duration_ms},
    };
}

nlohmann::json exec_fetch_url(const nlohmann::json& args) {
    const std::string url = args.value("url", "");
    const int max_chars = std::clamp(args.value("max_chars", 8000), 500, 32000);
    const std::string low = to_lower_copy(url);
    if (!(low.rfind("http://", 0) == 0 || low.rfind("https://", 0) == 0)) {
        return {{"ok", false}, {"output", "Only http:// and https:// URLs are allowed"}, {"duration_ms", 0}};
    }
    // Block obvious SSRF targets
    const auto host_start = low.find("://") + 3;
    const auto host_end = low.find_first_of(":/?#", host_start);
    const std::string host = low.substr(host_start, host_end == std::string::npos ? std::string::npos : host_end - host_start);
    if (host == "localhost" || host == "0.0.0.0" || host == "[::1]" ||
        host.rfind("127.", 0) == 0 || host.rfind("169.254.", 0) == 0) {
        return {{"ok", false}, {"output", "Access to localhost/loopback addresses is blocked"}, {"duration_ms", 0}};
    }

    const std::string py_script = R"PY(
import os, re, html, urllib.request
url = os.environ.get("TROXL_URL", "")
max_c = int(os.environ.get("TROXL_MAX_CHARS", "8000"))
req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 (compatible; Troxl/0.6)"})
with urllib.request.urlopen(req, timeout=7) as r:
    raw = r.read(262144).decode("utf-8", errors="replace")
raw = re.sub(r'<(script|style|noscript)[^>]*>.*?</\1>', ' ', raw, flags=re.S|re.I)
text = html.unescape(re.sub(r'<[^>]+>', ' ', raw))
text = re.sub(r'[ \t]+', ' ', text)
text = re.sub(r'\n\s*\n+', '\n\n', text).strip()
print(text[:max_c])
)PY";

    const auto pr = run_process_with_timeout(
        "python3 -c \"$TROXL_PY\"",
        "",
        8000,
        {{"TROXL_URL", url}, {"TROXL_MAX_CHARS", std::to_string(max_chars)}, {"TROXL_PY", py_script}});

    return {
        {"ok", pr.ok},
        {"exit_code", pr.exit_code},
        {"url", url},
        {"output", pr.output},
        {"duration_ms", pr.duration_ms},
    };
}

std::filesystem::path default_base_dir() {
    std::error_code ec;
    const char* home = std::getenv("HOME");
    if (home != nullptr && *home != '\0' && std::filesystem::is_directory(home, ec)) {
        const auto canon = std::filesystem::canonical(home, ec);
        if (!ec) {
            return canon;
        }
    }
    return std::filesystem::current_path(ec);
}

std::filesystem::path expand_tilde_path(const std::string& raw) {
    if (raw == "~") {
        return default_base_dir();
    }
    if (raw.rfind("~/", 0) == 0) {
        return default_base_dir() / raw.substr(2);
    }
    return std::filesystem::path(raw);
}

nlohmann::json exec_list_files(const nlohmann::json& args, const std::string& workspace_dir) {
    std::string err;
    const std::string sub = args.value("path", ".");
    const int max_entries = std::clamp(args.value("max_entries", 200), 10, 500);
    const auto target_opt = ToolExecutor::resolve_workspace_path(workspace_dir, sub.empty() ? "." : sub, err);
    if (!target_opt) {
        return {{"ok", false}, {"output", err}};
    }
    std::error_code ec;
    const auto rel_base = workspace_dir.empty()
                              ? *target_opt
                              : std::filesystem::canonical(expand_tilde_path(workspace_dir), ec);
    if (!std::filesystem::is_directory(*target_opt, ec)) {
        return {{"ok", false}, {"output", "Target path is not a directory"}};
    }

    std::ostringstream oss;
    int count = 0;
    std::filesystem::recursive_directory_iterator it(*target_opt, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::recursive_directory_iterator end;
    while (it != end && count < max_entries) {
        const auto name = it->path().filename().string();
        if (it->is_directory(ec) && (name == ".git" || name == "node_modules" || name == ".cache")) {
            it.disable_recursion_pending();
        } else if (it.depth() >= 3 && it->is_directory(ec)) {
            it.disable_recursion_pending();
        }
        const auto rel = std::filesystem::relative(it->path(), rel_base, ec).string();
        if (it->is_directory(ec)) {
            oss << "[DIR]  " << rel << "/\n";
        } else {
            const auto sz = it->file_size(ec);
            oss << "[FILE] " << rel << " (" << sz << " B)\n";
        }
        ++count;
        it.increment(ec);
    }
    if (count == 0) {
        oss << "(empty directory)\n";
    }
    return {{"ok", true}, {"count", count}, {"output", oss.str()}};
}

nlohmann::json exec_read_file(const nlohmann::json& args, const std::string& workspace_dir) {
    std::string err;
    const std::string path_arg = args.value("path", "");
    if (path_arg.empty()) {
        return {{"ok", false}, {"output", "Missing 'path' argument"}};
    }
    const auto target_opt = ToolExecutor::resolve_workspace_path(workspace_dir, path_arg, err);
    if (!target_opt) {
        return {{"ok", false}, {"output", err}};
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(*target_opt, ec)) {
        return {{"ok", false}, {"output", "File does not exist or is not a regular file"}};
    }
    const auto sz = std::filesystem::file_size(*target_opt, ec);
    if (sz > 2ULL * 1024ULL * 1024ULL) {
        return {{"ok", false}, {"output", "File is larger than 2 MiB limit"}};
    }

    std::ifstream in(*target_opt, std::ios::binary);
    if (!in.is_open()) {
        return {{"ok", false}, {"output", "Failed to open file"}};
    }
    const std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.find('\0') != std::string::npos) {
        return {{"ok", false}, {"output", "Binary file cannot be read as text"}};
    }

    const int start_line = std::max(1, args.value("start_line", 1));
    const int end_line = std::max(start_line, args.value("end_line", start_line + 249));

    std::istringstream iss(raw);
    std::ostringstream oss;
    std::string line;
    int ln = 0;
    while (std::getline(iss, line)) {
        ++ln;
        if (ln >= start_line && ln <= end_line) {
            oss << ln << ": " << line << "\n";
        }
    }
    return {{"ok", true}, {"total_lines", ln}, {"output", oss.str()}};
}

nlohmann::json exec_write_file(const nlohmann::json& args, const std::string& workspace_dir) {
    std::string err;
    const std::string path_arg = args.value("path", "");
    const std::string content = args.value("content", "");
    if (path_arg.empty()) {
        return {{"ok", false}, {"output", "Missing 'path' argument"}};
    }
    const auto target_opt = ToolExecutor::resolve_workspace_path(workspace_dir, path_arg, err);
    if (!target_opt) {
        return {{"ok", false}, {"output", err}};
    }
    std::error_code ec;
    if (target_opt->has_parent_path()) {
        std::filesystem::create_directories(target_opt->parent_path(), ec);
    }
    std::ofstream out(*target_opt, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return {{"ok", false}, {"output", "Failed to open file for writing"}};
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return {
        {"ok", true},
        {"bytes_written", content.size()},
        {"output", "Wrote " + std::to_string(content.size()) + " bytes to " + path_arg},
    };
}

nlohmann::json exec_edit_file(const nlohmann::json& args, const std::string& workspace_dir) {
    std::string err;
    const std::string path_arg = args.value("path", "");
    const std::string target = args.value("target", "");
    const std::string replacement = args.value("replacement", "");
    if (path_arg.empty() || target.empty()) {
        return {{"ok", false}, {"output", "Missing 'path' or 'target' argument"}};
    }
    const auto target_opt = ToolExecutor::resolve_workspace_path(workspace_dir, path_arg, err);
    if (!target_opt) {
        return {{"ok", false}, {"output", err}};
    }
    std::ifstream in(*target_opt, std::ios::binary);
    if (!in.is_open()) {
        return {{"ok", false}, {"output", "Failed to open file for reading"}};
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    int count = 0;
    for (std::size_t pos = 0; (pos = text.find(target, pos)) != std::string::npos;) {
        text.replace(pos, target.size(), replacement);
        pos += replacement.size();
        ++count;
    }
    if (count == 0) {
        return {{"ok", false}, {"output", "Target snippet not found in " + path_arg}};
    }

    std::ofstream out(*target_opt, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return {{"ok", false}, {"output", "Failed to write updated file"}};
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return {
        {"ok", true},
        {"replacements", count},
        {"output", "Applied " + std::to_string(count) + " replacement(s) in " + path_arg},
    };
}

nlohmann::json exec_run_shell(const nlohmann::json& args, const std::string& workspace_dir) {
    std::string err;
    const std::string command = args.value("command", "");
    if (command.empty()) {
        return {{"ok", false}, {"output", "Missing 'command' argument"}};
    }
    const auto root_opt = ToolExecutor::resolve_workspace_path(workspace_dir, ".", err);
    if (!root_opt) {
        return {{"ok", false}, {"output", err}};
    }
    const auto pr = run_process_with_timeout(command, root_opt->string(), 15000);
    return {
        {"ok", pr.ok},
        {"exit_code", pr.exit_code},
        {"timed_out", pr.timed_out},
        {"output", pr.output.empty() && pr.ok ? "(no output)" : pr.output},
        {"duration_ms", pr.duration_ms},
    };
}

} // namespace

std::optional<std::filesystem::path> ToolExecutor::resolve_workspace_path(
    const std::string& workspace_dir,
    const std::string& rel_or_abs,
    std::string& err_out) {
    std::error_code ec;
    if (workspace_dir.empty()) {
        const auto base = default_base_dir();
        const auto input_path = expand_tilde_path(rel_or_abs.empty() ? "." : rel_or_abs);
        const auto candidate = input_path.is_absolute() ? input_path : (base / input_path);
        const auto resolved = std::filesystem::weakly_canonical(candidate, ec);
        if (ec) {
            err_out = "Некорректный путь: " + ec.message();
            return std::nullopt;
        }
        return resolved;
    }

    const auto ws_expanded = expand_tilde_path(workspace_dir);
    if (!std::filesystem::is_directory(ws_expanded, ec)) {
        err_out = "Рабочая папка не существует: " + workspace_dir;
        return std::nullopt;
    }
    const auto root = std::filesystem::canonical(ws_expanded, ec);
    if (ec) {
        err_out = "Не удалось разрешить путь рабочей папки: " + ec.message();
        return std::nullopt;
    }
    const auto input_path = expand_tilde_path(rel_or_abs.empty() ? "." : rel_or_abs);
    const std::filesystem::path candidate = input_path.is_absolute() ? input_path : (root / input_path);
    const auto resolved = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        err_out = "Некорректный путь: " + ec.message();
        return std::nullopt;
    }

    auto [r_it, c_it] = std::mismatch(root.begin(), root.end(), resolved.begin(), resolved.end());
    if (r_it != root.end()) {
        err_out = "Доступ запрещён: путь выходит за пределы рабочей папки (" + root.string() + ").";
        return std::nullopt;
    }
    return resolved;
}

nlohmann::json ToolExecutor::tool_schemas_json(bool has_workspace) {
    nlohmann::json tools = nlohmann::json::array({
        {
            {"type", "function"},
            {"function", {
                {"name", "check_code"},
                {"description", "Check syntax and compilation of code without executing it. Supports python, javascript, typescript, cpp, c, bash, rust, go, json, html."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"language", {{"type", "string"}, {"enum", {"python","javascript","typescript","cpp","c","bash","rust","go","json","html"}}}},
                        {"code", {{"type", "string"}}}
                    }},
                    {"required", {"language","code"}}
                }}
            }}
        },
        {
            {"type", "function"},
            {"function", {
                {"name", "run_code"},
                {"description", "Run a self-contained code snippet in a temporary sandbox directory (10s timeout) and return stdout/stderr. Supports python, javascript, bash, cpp, c."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"language", {{"type", "string"}, {"enum", {"python","javascript","bash","cpp","c"}}}},
                        {"code", {{"type", "string"}}}
                    }},
                    {"required", {"language","code"}}
                }}
            }}
        },
        {
            {"type", "function"},
            {"function", {
                {"name", "web_search"},
                {"description", "Search the web via DuckDuckGo and return titles, URLs, and snippets."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"query", {{"type", "string"}}},
                        {"max_results", {{"type", "integer"}}}
                    }},
                    {"required", {"query"}}
                }}
            }}
        },
        {
            {"type", "function"},
            {"function", {
                {"name", "fetch_url"},
                {"description", "Fetch an http/https webpage and extract readable plain text."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"url", {{"type", "string"}}},
                        {"max_chars", {{"type", "integer"}}}
                    }},
                    {"required", {"url"}}
                }}
            }}
        },
        {
            {"type", "function"},
            {"function", {
                {"name", "system_info"},
                {"description", "Get live CPU, RAM, and GPU telemetry (temperature, VRAM, utilization) from the host running the tools."},
                {"parameters", {{"type", "object"}, {"properties", nlohmann::json::object()}}}
            }}
        }
    });

    if (has_workspace) {
        tools.push_back({
            {"type", "function"},
            {"function", {
                {"name", "list_files"},
                {"description", "List files and directories inside the configured workspace folder (up to depth 3)."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"path", {{"type", "string"}, {"description", "Relative path inside workspace (default '.')"}}},
                        {"max_entries", {{"type", "integer"}}}
                    }}
                }}
            }}
        });
        tools.push_back({
            {"type", "function"},
            {"function", {
                {"name", "read_file"},
                {"description", "Read lines of a text file inside the configured workspace folder."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"path", {{"type", "string"}}},
                        {"start_line", {{"type", "integer"}}},
                        {"end_line", {{"type", "integer"}}}
                    }},
                    {"required", {"path"}}
                }}
            }}
        });
        tools.push_back({
            {"type", "function"},
            {"function", {
                {"name", "write_file"},
                {"description", "Create or overwrite a file inside the configured workspace folder."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"path", {{"type", "string"}}},
                        {"content", {{"type", "string"}}}
                    }},
                    {"required", {"path","content"}}
                }}
            }}
        });
        tools.push_back({
            {"type", "function"},
            {"function", {
                {"name", "edit_file"},
                {"description", "Replace an exact text snippet inside a file in the configured workspace folder."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"path", {{"type", "string"}}},
                        {"target", {{"type", "string"}}},
                        {"replacement", {{"type", "string"}}}
                    }},
                    {"required", {"path","target","replacement"}}
                }}
            }}
        });
        tools.push_back({
            {"type", "function"},
            {"function", {
                {"name", "run_shell"},
                {"description", "Execute a shell command inside the configured workspace folder (15s timeout)."},
                {"parameters", {
                    {"type", "object"},
                    {"properties", {
                        {"command", {{"type", "string"}}}
                    }},
                    {"required", {"command"}}
                }}
            }}
        });
    }
    return tools;
}

nlohmann::json ToolExecutor::execute(
    const std::string& tool_name,
    const nlohmann::json& args,
    const std::string& workspace_dir,
    monitor::SystemMonitor* monitor) {
    if (tool_name == "check_code") return exec_check_code(args);
    if (tool_name == "run_code") return exec_run_code(args);
    if (tool_name == "web_search") return exec_web_search(args);
    if (tool_name == "fetch_url") return exec_fetch_url(args);
    if (tool_name == "system_info") {
        monitor::SystemMonitor local_mon;
        const auto snap = (monitor ? monitor : &local_mon)->sample().to_json();
        return {{"ok", true}, {"output", snap.dump(2)}, {"metrics", snap}};
    }
    if (tool_name == "list_files") return exec_list_files(args, workspace_dir);
    if (tool_name == "read_file") return exec_read_file(args, workspace_dir);
    if (tool_name == "write_file") return exec_write_file(args, workspace_dir);
    if (tool_name == "edit_file") return exec_edit_file(args, workspace_dir);
    if (tool_name == "run_shell") return exec_run_shell(args, workspace_dir);
    return {{"ok", false}, {"output", "Unknown tool: " + tool_name}};
}

} // namespace engine::api
