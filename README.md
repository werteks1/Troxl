# Troxl

Локальный LLM inference orchestrator & auto-tuner на C++20 поверх `llama.cpp`, ориентированный на неоднородные системы (несколько GPU, CPU, RAM, PCIe x1) и адаптивное распределение ресурсов с учётом длины контекста и стоимости передачи данных.

Архитектурный план и пошаговый план работ: [docs/LLM_ENGINE_PLAN_v2.1.md](docs/LLM_ENGINE_PLAN_v2.1.md), [docs/WORK_PLAN.md](docs/WORK_PLAN.md).

## Требования (целевая ОС — Linux)

- **ОС:** Ubuntu 22.04 / 24.04 (или совместимый дистрибутив Linux). *Windows на данном этапе не поддерживается.*
- **GPU / CUDA:** драйвер NVIDIA, CUDA Toolkit 12.x (`nvcc`, `cudart`, `nvml`).
- **Компилятор:** `gcc` / `g++` версии, совместимой с установленным CUDA Toolkit (обычно GCC 11–13 для CUDA 12.x), с поддержкой C++20.
- **Инструменты сборки:** `cmake >= 3.24`, `ninja`, `git`.
- **Дополнительно для v0.0:** `python3`, `sysbench` или `mbw` (для замера пропускной способности DDR5).

## Быстрый старт: веха v0.0 (базовые замеры на целевом ПК)

```bash
# 1. Проверить окружение (GPU, PCIe, nvcc, gcc, cmake, ninja)
./scripts/setup_check.sh

# 2. Склонировать llama.cpp (опционально закрепить commit через LLAMA_COMMIT=<hash>)
./scripts/fetch_llama.sh

# 3. Собрать llama.cpp с CUDA для SM 7.5 (RTX 2060S / GTX 1660 Ti)
./scripts/build_llama.sh

# 4. Запустить всё сразу для вашей GGUF-модели (проверка, сборка, gguf_info, DDR5, sweep)
./scripts/run_all_v00.sh /path/to/model.gguf
```

Отдельные скрипты в `scripts/`:
- `gguf_info.sh <model.gguf>` — дамп метаданных GGUF (архитектура, слои внимания, MoE-эксперты).
- `mem_bandwidth.sh` — замер пропускной способности DDR5 (`mbw` или `sysbench`).
- `bench_sweep.sh <model.gguf>` — перебор параметров `llama-bench` (`--n-cpu-moe`, `-t`, `-ctk/-ctv`, `-fa`, `EXTRA_ARGS`) с сохранением в `results/sweep_<ts>.jsonl`.

## Сборка C++ CLI (v0.1)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Сборка без CUDA (например, на macOS для разработки и тестов парсера):

```bash
cmake -S . -B build -G Ninja -DENGINE_WITH_CUDA=OFF
cmake --build build
ctest --test-dir build --output-on-failure
```

## Использование CLI

```bash
# Обнаружение GPU (CUDA/NVML), CPU и RAM
./build/engine detect

# Инспекция метаданных и тензоров GGUF без загрузки весов
./build/engine inspect /path/to/model.gguf

# Запуск llama-bench с парсингом JSON и сохранением в results/
./build/engine bench /path/to/model.gguf --llama-bench external/llama.cpp/build/bin/llama-bench --args "-ngl 99 -fa 1 -ctk q8_0 -ctv q8_0"
```
