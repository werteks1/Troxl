#include "engine/monitor/SystemMonitor.hpp"

#include <cmath>
#include <iostream>

namespace {

#define EXPECT_TRUE(cond)                                                      \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << "\n"; \
            return 1;                                                          \
        }                                                                      \
    } while (0)

} // namespace

int main() {
    // 1. CPU delta calculation
    engine::monitor::CpuTicks prev{100, 200};
    engine::monitor::CpuTicks curr{125, 300}; // +25 idle out of +100 total => 75% busy
    const double pct = engine::monitor::SystemMonitor::compute_usage_pct(prev, curr);
    EXPECT_TRUE(std::abs(pct - 75.0) < 0.01);

    // Zero delta must not divide by zero
    EXPECT_TRUE(engine::monitor::SystemMonitor::compute_usage_pct(curr, curr) == 0.0);

    // 2. Live sample & JSON serialization must succeed on macOS and Linux
    engine::monitor::SystemMonitor mon;
    const auto snap = mon.sample();
    const auto j = snap.to_json();
    EXPECT_TRUE(j.contains("timestamp_ms"));
    EXPECT_TRUE(j.contains("cpu"));
    EXPECT_TRUE(j.contains("memory"));
    EXPECT_TRUE(j.contains("gpus"));
    EXPECT_TRUE(j["timestamp_ms"].get<std::int64_t>() > 0);

    std::cout << "test_monitor PASSED\n";
    return 0;
}
