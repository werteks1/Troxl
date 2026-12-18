# Как устроен inference-engine

Обзор локальной версии `0.1.0`, коммит `1f1c014`. `inference-engine` — C++20 CLI для изучения GGUF-моделей, обнаружения оборудования и воспроизводимых замеров через `llama-bench`. Цель проекта — подобрать размещение весов и состояния модели между CPU, RAM и двумя разными GPU с учётом длины контекста и пропускной способности PCIe. Общий замысел описан в [плане v2.1](LLM_ENGINE_PLAN_v2.1.md), действующий порядок экспериментов — в [WORK_PLAN.md](WORK_PLAN.md).

На сегодня `llama.cpp` выполняет вычисления в отдельном процессе. C++ CLI запускает одиночный `llama-bench`, Bash перебирает настройки, а Python-скрипт измеряет ответы через `llama-server`. Автоматическое распределение и загрузка профилей пока запланированы.

## Что происходит при запуске

```mermaid
flowchart LR
    CLI[engine / main.cpp]
    CLI -->|detect| HW[CPUDiscovery и GPUDiscovery]
    CLI -->|inspect| GGUF[ModelInspector]
    CLI -->|bench| RUN[BenchRunner]
    RUN -->|отдельный процесс| LLAMA[llama-bench]
    RUN --> JSON[results / JSON]
    SWEEP[bench_sweep.sh] -->|перебор аргументов| LLAMA
    SWEEP --> JSONL[results / JSONL и лог ошибок]
    E2E[bench_server_e2e.py] -->|локальные потоковые запросы| SERVER[llama-server]
    E2E --> REPORT[results / JSON и лог сервера]
```

| Команда | Где читать | Что делает |
| --- | --- | --- |
| `engine detect` | [CPUDiscovery](../src/hardware/CPUDiscovery.cpp), [GPUDiscovery](../src/hardware/GPUDiscovery.cpp) | Читает CPU и RAM из `/proc` на Linux. Через CUDA получает список GPU и VRAM, через NVML — текущую ширину и поколение PCIe. |
| `engine inspect MODEL [--tensors]` | [ModelInspector](../src/model/ModelInspector.cpp), [ModelMetadata](../include/engine/model/ModelInspector.hpp) | Читает метаданные и описания тензоров GGUF v2/v3 без чтения весов. Показывает архитектуру, параметры внимания и MoE, оценку размера по типам GGML. Тензоры экспертов определяет по `_exps` в имени. |
| `engine bench MODEL [--llama-bench PATH] [--args FLAGS]` | [BenchRunner](../src/runner/BenchRunner.cpp) | Запускает `llama-bench -o json`, разбирает его stdout, сохраняет результат в `results/` относительно текущего каталога и выводит среднюю скорость и разброс для обработки промпта (`pp`) и генерации (`tg`). |
| `./scripts/bench_sweep.sh MODEL` | [bench_sweep.sh](../scripts/bench_sweep.sh) | Напрямую запускает `llama-bench` для разных значений числа CPU-потоков, типов KV-кэша, Flash Attention и числа слоёв с экспертами на CPU, если сборка поддерживает `--n-cpu-moe`. Пишет JSONL и лог ошибок в `results/` внутри репозитория. |
| `python3 scripts/bench_server_e2e.py --help` | [bench_server_e2e.py](../scripts/bench_server_e2e.py) | Запускает локальный `llama-server`, отправляет потоковые запросы и записывает задержку первого токена, скорости, снимки VRAM и результат retrieval-проверки в режиме `needle16k`. |

Точку входа и аргументы команд смотри в [src/main.cpp](../src/main.cpp#L125). В [CMakeLists.txt](../CMakeLists.txt) модули собираются в статическую библиотеку `engine_core`. К ней подключаются CLI `engine` и тест парсера. CLI11 разбирает аргументы, spdlog пишет логи, nlohmann/json разбирает результаты замеров. Скрипты собирают `llama.cpp` отдельно, в `external/llama.cpp`.

## Где заканчивается текущая реализация

| Модуль | Что есть сейчас | Роль по плану |
| --- | --- | --- |
| [HardwareProfiler](../src/hardware/HardwareProfiler.cpp) | `measure_transfers()` возвращает пустые метрики. | Измерить пропускную способность и задержку передач между CPU и GPU, а также между GPU, если доступно P2P. |
| [MemoryManager](../src/memory/MemoryManager.cpp) | `DeviceBudget::fits()` сравнивает сумму статей с доступной памятью. Расчёт самих бюджетов возвращает пустой список. | Оценивать веса, KV-кэш, состояние рекуррентных слоёв, рабочие буферы и резерв для каждого устройства. |
| [PlacementPlanner](../src/scheduler/PlacementPlanner.cpp) | `generate_candidates()` возвращает пустой список. | Генерировать допустимые варианты распределения модели и параметров `llama.cpp`. |
| [AutoTuner](../src/optimizer/AutoTuner.cpp) | `tune()` возвращает конфигурацию по умолчанию. | Замерять кандидатов и сохранять лучший профиль под конкретную модель, оборудование и нагрузку. |

Эти четыре модуля входят в сборку. Текущие CLI-команды обращаются напрямую к обнаружению оборудования, инспектору модели и раннеру. Папки `configs/profiles/`, `kernels/` и `benchmarks/` пока содержат только `.gitkeep`.

## В каком порядке изучать проект

1. **Запустить CLI.** Из корня репозитория выполнить команды ниже. На macOS `detect` показывает число логических потоков через `std::thread`. Полный путь обнаружения оборудования рассчитан на Linux с NVIDIA CUDA/NVML.

   ```bash
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DENGINE_WITH_CUDA=OFF
   cmake --build build
   ctest --test-dir build -R '^gguf_parser_test$' --output-on-failure
   ./build/engine --help
   ./build/engine detect
   ```

2. **Проследить путь от GGUF до вывода.** Прочитать [тест парсера](../tests/test_gguf_parser.cpp#L69), затем `ModelInspector::inspect()` и `cmd_inspect()`. На своей модели запустить `./build/engine inspect /path/to/model.gguf --tensors`. Поле `Context Length` берётся из файла. Фактически обработанную длину контекста и потребление памяти нужно измерять при запуске модели.
3. **Проследить путь замера.** Пройти от `cmd_bench()` к `BenchRunner::run()`, затем открыть `bench_sweep.sh`. Первый путь удобен для проверки одной конфигурации, второй — для сравнения нескольких. В `bench_sweep.sh` можно ограничить число комбинаций через `NCPUMOE`, `THREADS`, `KV` и `FA`.
4. **Повторить базовый прогон на целевом ПК.** На Linux с NVIDIA собрать `llama.cpp` с выбранным коммитом через `LLAMA_COMMIT` и запустить `./scripts/run_all_v00.sh /path/to/model.gguf`. Скрипт проверяет окружение, собирает backend, снимает сведения о модели, пытается замерить DDR5 и запускает перебор. Сборка записывает коммит backend в `results/llama_commit.txt`. Версию и поддерживаемые флаги сверять с конкретной сборкой `llama-bench`.

## Порядок дальнейшей разработки

1. **Довести однокарточную базовую линию.** Начать с конфигураций и замеров из [WORK_PLAN.md](WORK_PLAN.md). Сравнить `llama-server` и Strata на одинаковых запросах, проверяя настройки MoE-кэша, n-gram speculation и влияние длины контекста. Итог — сопоставимые JSON-отчёты и таблица коротких и длинных прогонов.
2. **Добавить бюджет памяти, варианты размещения и профили для одной GPU.** Использовать сведения из `detect` и `inspect`, чтобы оценить веса, KV, SSM и рабочие буферы. Проверить оценки на фактических прогонах, подобрать конфигурацию для повторного запуска после OOM и сохранять лучший измеренный вариант под заданную нагрузку.
3. **Сравнить две GPU после установки райзера.** Измерить PCIe и сравнить резидентных экспертов на GTX и послойное распределение с однокарточной базой на одинаковой нагрузке. Зафиксировать, с какими запросами второе устройство даёт выигрыш.

Прямое подключение `libllama` и изменения GGML имеют смысл после замеров, если найденное ограничение требует доступа к backend. Целевое оборудование, длинные контексты и поздние этапы описаны в [дорожной карте v2.1](LLM_ENGINE_PLAN_v2.1.md#11-дорожная-карта).

## Что проверено для этого обзора

- Свежая сборка на macOS arm64 без CUDA прошла с уже скачанными зависимостями. Единственный тест проекта `gguf_parser_test` прошёл.
- На `456d69d` проверены `detect` в режиме без CUDA, `inspect` на синтетическом GGUF и `bench` с подставным `llama-bench`, включая вывод `pp`/`tg` и запись JSON. На `1f1c014` проверен `--help` E2E-скрипта.
- Результаты замеров владельца на реальной модели приведены в [WORK_PLAN.md](WORK_PLAN.md). Для повторного прогона на целевом ПК нужны модель и закреплённая сборка `llama.cpp`.
- Graphify не индексирует `inference-engine` в доступном рабочем пространстве. Схема сверена с локальными исходниками.
