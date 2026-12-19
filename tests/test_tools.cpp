#include "engine/api/ToolExecutor.hpp"

#include <filesystem>
#include <iostream>
#include <string>

namespace {

#define EXPECT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << "\n";         \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

} // namespace

int main() {
    using engine::api::ToolExecutor;

    const auto ws = std::filesystem::temp_directory_path() / "troxl_tools_test_ws";
    std::error_code ec;
    std::filesystem::remove_all(ws, ec);
    std::filesystem::create_directories(ws, ec);
    const std::string ws_str = ws.string();

    // 1. Workspace jail checks (when workspace_dir is specified)
    std::string err;
    EXPECT_TRUE(!ToolExecutor::resolve_workspace_path(ws_str, "../outside.txt", err).has_value());
    EXPECT_TRUE(!ToolExecutor::resolve_workspace_path(ws_str, "/etc/passwd", err).has_value());
    EXPECT_TRUE(ToolExecutor::resolve_workspace_path(ws_str, "sub/hello.txt", err).has_value());

    // 2. write_file -> read_file -> edit_file -> list_files
    const auto w_res = ToolExecutor::execute("write_file", {{"path", "sub/hello.txt"}, {"content", "line1\nhello world\nline3\n"}}, ws_str);
    EXPECT_TRUE(w_res.value("ok", false));

    const auto r_res = ToolExecutor::execute("read_file", {{"path", "sub/hello.txt"}, {"start_line", 1}, {"end_line", 10}}, ws_str);
    EXPECT_TRUE(r_res.value("ok", false));
    EXPECT_TRUE(r_res.value("output", "").find("hello world") != std::string::npos);

    const auto e_res = ToolExecutor::execute("edit_file", {{"path", "sub/hello.txt"}, {"target", "world"}, {"replacement", "Troxl"}}, ws_str);
    EXPECT_TRUE(e_res.value("ok", false));
    EXPECT_TRUE(e_res.value("replacements", 0) == 1);

    const auto r2_res = ToolExecutor::execute("read_file", {{"path", "sub/hello.txt"}}, ws_str);
    EXPECT_TRUE(r2_res.value("output", "").find("hello Troxl") != std::string::npos);

    const auto l_res = ToolExecutor::execute("list_files", {{"path", "."}}, ws_str);
    EXPECT_TRUE(l_res.value("ok", false));
    EXPECT_TRUE(l_res.value("output", "").find("hello.txt") != std::string::npos);

    // 3. Unrestricted mode when workspace is empty (works without a pinned project folder)
    const auto free_path = ToolExecutor::resolve_workspace_path("", (ws / "sub/hello.txt").string(), err);
    EXPECT_TRUE(free_path.has_value());
    const auto free_read = ToolExecutor::execute("read_file", {{"path", (ws / "sub/hello.txt").string()}}, "");
    EXPECT_TRUE(free_read.value("ok", false));
    EXPECT_TRUE(free_read.value("output", "").find("hello Troxl") != std::string::npos);
    const auto free_list = ToolExecutor::execute("list_files", {{"path", ws_str}}, "");
    EXPECT_TRUE(free_list.value("ok", false));
    const auto free_shell = ToolExecutor::execute("run_shell", {{"command", "echo free_mode_ok"}}, "");
    EXPECT_TRUE(free_shell.value("ok", false));
    EXPECT_TRUE(free_shell.value("output", "").find("free_mode_ok") != std::string::npos);

    // 4. check_code & run_code
    const auto chk_ok = ToolExecutor::execute("check_code", {{"language", "python"}, {"code", "def f(x):\n    return x + 1\n"}}, "");
    EXPECT_TRUE(chk_ok.value("ok", false));

    const auto chk_bad = ToolExecutor::execute("check_code", {{"language", "python"}, {"code", "def f(:\n"}}, "");
    EXPECT_TRUE(!chk_bad.value("ok", true));

    const auto run_py = ToolExecutor::execute("run_code", {{"language", "python"}, {"code", "print(6 * 7)"}}, "");
    EXPECT_TRUE(run_py.value("ok", false));
    EXPECT_TRUE(run_py.value("output", "").find("42") != std::string::npos);

    // 5. run_shell & system_info & SSRF block on fetch_url
    const auto sh_res = ToolExecutor::execute("run_shell", {{"command", "echo troxl_ok"}}, ws_str);
    EXPECT_TRUE(sh_res.value("ok", false));
    EXPECT_TRUE(sh_res.value("output", "").find("troxl_ok") != std::string::npos);

    const auto sys_res = ToolExecutor::execute("system_info", nlohmann::json::object(), "");
    EXPECT_TRUE(sys_res.value("ok", false));
    EXPECT_TRUE(sys_res.contains("metrics"));

    const auto ssrf_res = ToolExecutor::execute("fetch_url", {{"url", "http://127.0.0.1:8090/"}}, "");
    EXPECT_TRUE(!ssrf_res.value("ok", true));

    // 6. Schema counts
    EXPECT_TRUE(ToolExecutor::tool_schemas_json(false).size() == 5);
    EXPECT_TRUE(ToolExecutor::tool_schemas_json(true).size() == 10);

    std::filesystem::remove_all(ws, ec);
    std::cout << "test_tools PASSED\n";
    return 0;
}
