# Troxl — Baseline Report (P0)

Дата фиксации: **2026-12-25**

## 1. Окружение и идентификаторы

| Параметр | Значение |
| --- | --- |
| Базовый SHA Troxl | `56ee758` (`main`) |
| SHA backend `llama.cpp` | `5dc06f60e3f02e04ff3a571343f91a11529229d3` + `patches/0001-moe-cache-expert-profile.patch` (`M src/llama-moe-cache.cpp`) |
| ОС / ядро (Linux-ПК) | `Linux werteks-ubuntu 7.0.0-44-generic #44~24.04.1-Ubuntu SMP PREEMPT_DYNAMIC x86_64` |
| CPU / RAM | AMD Ryzen 5 7500F (6 физических ядер `0-5`, SMT `6-11`, AVX2=yes, AVX-512F=yes), `30.80 GiB` DDR5 (`28.02 GiB` свободно перед прогоном) |
| GPU 0 | NVIDIA GeForce RTX 2060 SUPER, UUID `GPU-af5e17e1-874d-8791-4460-c100728b4490`, PCI `00000000:01:00.0`, `8192 MiB` (`7798 MiB` usable / CUDA `7796 MiB`), SM `7.5` |
| GPU 1 | **Не установлена** (райзер GTX 1660 Ti 6 ГБ PCIe 3.0 x1 ожидается; аппаратная проверка 2-GPU открыта) |
| Драйвер NVIDIA | `620.73.04` |
| CUDA Toolkit (`nvcc`) | `12.0.140` (`cuda_12.0.r12.0/compiler.32267302_0`) |
| Топология PCIe | GPU 0: max `Gen3 x16` (idle `Gen1 x16`, под нагрузкой `Gen3 x16`) |
| Сборка Troxl (PC) | `CMAKE_BUILD_TYPE=Release`, `ENGINE_WITH_CUDA=ON`, `ENGINE_BUILD_TESTS=ON` |
| Сборка `llama.cpp` (PC) | `CMAKE_BUILD_TYPE=Release`, `GGML_CUDA=ON`, `CMAKE_CUDA_ARCHITECTURES=75` |
| Модель GGUF | `/media/werteks/Новый том/models/sc117/qwen4-kxl/Qwen4-35B-A3B-abliterated-UD-Q4_K_XL-00001-of-00002.gguf` (2 шарда: `24G` + `11G`, итого `33.74 GiB` / `912` тензоров) |
| Архитектура / состав | `qwen4exp`, 41 блок (`full_attn=10`, `ssm=30`, `mtp=1`), `context_length=1048576`, `embedding=2048`, heads `16` (KV `2`, `D_k=D_v=256`), MoE `256` экспертов (`used=8`), Trunk `2.57 GiB`, MoE experts `20.44 GiB` (`123` тензора), PLE `10.73 GiB` |
| Квантизация | `UD-Q4_K_XL` (включая `IQ4_NL 11.00 GiB`, `BF16 0.07 GiB`, `F32 0.09 GiB`) |

## 2. Сборка, тесты и проверка флагов backend

Команды:

- macOS (`ENGINE_WITH_CUDA=OFF`):
  `cmake -B build -DENGINE_WITH_CUDA=OFF -DENGINE_BUILD_TESTS=ON && cmake --build build -j && ctest --test-dir build --output-on-failure`
  Результат: **5/5 passed** (`gguf_parser_test`, `planner_test`, `monitor_test`, `tools_test`, `bench_e2e_test`).
- Linux-ПК (`ENGINE_WITH_CUDA=ON`):
  `cmake -B build -DENGINE_WITH_CUDA=ON -DENGINE_BUILD_TESTS=ON && cmake --build build -j && ctest --test-dir build --output-on-failure`
  Результат: **5/5 passed** (`gguf_parser_test`, `planner_test`, `monitor_test`, `tools_test`, `bench_e2e_test`).
  После исправления wall-clock тайм-аута в `scripts/bench_server_e2e.py`: `python3 tests/test_bench_e2e.py` — **6/6 passed** на macOS и Linux-ПК.

Проверка флагов `llama-server --help` и `--list-devices`:
- Доступные устройства: `CUDA0: NVIDIA GeForce RTX 2060 SUPER (7796 MiB, 7410 MiB free)`.
- Подтверждена поддержка: `-cmoe`, `-ncmoe`, `--moe-cache-mib`, `--moe-cache-cpu-share`, `--moe-cache-fit`, `-fitt`/`--fit-target`, `-ctk`, `-ctv`, `-lm`, `-dev`/`--device`, `-sm`/`--split-mode`, `-ts`/`--tensor-split`, `-mg`/`--main-gpu`, `--spec-type` (включая `draft-mtp`, `ngram-*`), `--spec-draft-n-max`, `--seed`.

## 3. Dry-run и эталонный прямой запуск `llama-server`

Dry-run:
```bash
./build/engine run "/media/werteks/Новый том/models/sc117/qwen4-kxl/Qwen4-35B-A3B-abliterated-UD-Q4_K_XL-00001-of-00002.gguf" --ctx 16384 --profile performance --dry-run
```
Вывод (загружен сохранённый профиль `qwen4exp_qwen4-35b-a3b-abliterated-ud_gpu-af5e17e1_16k_performance`, `warm=52.69 tok/s`):
```text
'external/llama.cpp/build/bin/llama-server' --host 0.0.0.0 --port 8081 -m '/media/werteks/Новый том/models/sc117/qwen4-kxl/Qwen4-35B-A3B-abliterated-UD-Q4_K_XL-00001-of-00002.gguf' '-ngl' '99' '-cmoe' '--moe-cache-fit' '--fit-target' '512' '--moe-cache-cpu-share' '0.85' '-lm' 'dio' '-ctk' 'q8_0' '-ctv' 'q8_0' '-fa' 'on' '-c' '16384' '-ub' '512' '-b' '4096' '-np' '1' '-t' '5' '-tb' '6' '--cpu-range' '1-5' '--cpu-strict' '1' '--spec-type' 'draft-mtp' '--spec-draft-n-max' '2'
```
Те же аргументы переданы в `llama-server` через `scripts/bench_server_e2e.py --mode protocol` (`--host 127.0.0.1 --port 8081`). Старт сервера до `/health` = `26.29–26.94 s`.

## 4. Результаты протокола измерений (исходная точка `56ee758`)

Параметры: `warmup=1` (холодный прогон отдельно), `repeats=3`, `seed=42`, `temperature=0.0`, `cache_prompt=false` + уникальный run-tag (`cache_n=0` во всех прогонах).

| SHA / профиль | GPU | Сценарий (вход / окно) | TTFT, мс (медиана) | Prefill, ток/с (медиана) | Decode, ток/с (медиана) | Total, с (медиана) | Пик VRAM по GPU, МиБ | Пик RAM, МиБ | Статус |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| `56ee758` / `16k_performance` (`q8_0/q8_0`, `ub=512`, `share=0.85`, `mtp=2`) | RTX 2060S | `1014–1015 / 16K` (out 256) | `3054.1` | `336.59` | `57.70` | `7.474` | `7506` (load `7344`, free `292`) | `25950` | `ok` |
| `56ee758` / `16k_performance` (`q8_0/q8_0`, `ub=512`, `share=0.85`, `mtp=2`) | RTX 2060S | `12055 / 16K` (out 256) | `32223.4` | `375.36` | `54.71` | `36.884` | `7500` (load `7356`, free `298`) | `26389` | `ok` |
| `56ee758` / `256k_long-context` (`q4_0/q4_0`, `ub=128`, `share=0.95`, `mtp=2`) | RTX 2060S | `1013–1015 / 256K` (out 256) | `7894.8` | `128.91` | `47.50` | `13.263` | `7572` (load `7376`, free `226`) | `26394` | `ok` |
| `56ee758` / `256k_long-context` (`q4_0/q4_0`, `ub=128`, `share=0.95`, `mtp=2`) | RTX 2060S | `245760 / 256K` (timeout 45s) | — | `141.01` (на `4109` tok)* | — | — | `7504` (load `7376`, free `294`) | `25858` | `timeout` (`port_released=true`) |

\* В первом незавершённом запуске `256k_full` (остановлен после исправления SSE keep-alive бага) сервер дошёл до `36877` токенов со скоростью `145.50 tok/s` (`t=253.45 s`), что даёт расчётное полное время prefill `245760` токенов ~28 минут (`~1690 s`).

### Отдельные прогоны (для воспроизводимости)

- **`base_p1_16k_short`** (`results/e2e_base_p1_16k_short.json`, `vram_before=295/7503 MiB`, `moe-cache-mib=3853`):
  - `warmup_1`: in=`1015`, `cache_n=0`, TTFT=`3379.4 ms`, pp=`300.52 tok/s`, tg=`53.91 tok/s`, total=`8.109 s`
  - `run1`: in=`1015`, `cache_n=0`, TTFT=`3093.3 ms`, pp=`332.20 tok/s`, tg=`53.11 tok/s`, total=`7.895 s`
  - `run2`: in=`1015`, `cache_n=0`, TTFT=`3054.1 ms`, pp=`336.59 tok/s`, tg=`57.70 tok/s`, total=`7.474 s`
  - `run3`: in=`1014`, `cache_n=0`, TTFT=`3033.5 ms`, pp=`338.48 tok/s`, tg=`60.14 tok/s`, total=`7.274 s`
- **`base_p1_16k_long`** (`results/e2e_base_p1_16k_long.json`, `vram_before=213/7585 MiB`, `moe-cache-mib=3934`):
  - `warmup_1`: in=`12055`, `cache_n=0`, TTFT=`32945.8 ms`, pp=`365.96 tok/s`, tg=`54.71 tok/s`, total=`37.607 s`
  - `run1`: in=`12055`, `cache_n=0`, TTFT=`31994.9 ms`, pp=`378.12 tok/s`, tg=`54.11 tok/s`, total=`36.708 s`
  - `run2`: in=`12055`, `cache_n=0`, TTFT=`32431.8 ms`, pp=`372.97 tok/s`, tg=`56.45 tok/s`, total=`36.949 s`
  - `run3`: in=`12055`, `cache_n=0`, TTFT=`32223.4 ms`, pp=`375.36 tok/s`, tg=`54.71 tok/s`, total=`36.884 s`
- **`base_p1_256k_short`** (`results/e2e_base_p1_256k_short.json`, `vram_before=145/7653 MiB`, `moe-cache-mib=1380`):
  - `warmup_1`: in=`1013`, `cache_n=0`, TTFT=`8006.5 ms`, pp=`126.55 tok/s`, tg=`41.53 tok/s`, total=`14.147 s`
  - `run1`: in=`1015`, `cache_n=0`, TTFT=`8165.2 ms`, pp=`124.88 tok/s`, tg=`46.15 tok/s`, total=`13.691 s`
  - `run2`: in=`1013`, `cache_n=0`, TTFT=`7894.8 ms`, pp=`128.91 tok/s`, tg=`47.50 tok/s`, total=`13.263 s`
  - `run3`: in=`1013`, `cache_n=0`, TTFT=`7859.8 ms`, pp=`129.48 tok/s`, tg=`50.47 tok/s`, total=`12.912 s`

## 5. Найденные проблемы в базовом замере и проверка гигиены портов

1. **Per-read тайм-аут `urlopen` обходился SSE keep-alive:** при запуске `256k_full` сервер слал периодические keep-alive строки, из-за чего запрос не прерывался по `--request-timeout 180`. Исправлено в `scripts/bench_server_e2e.py` (жёсткий wall-clock deadline + уменьшение socket timeout до остатка времени), покрыто тестом `test_wall_clock_timeout_with_sse_keepalives`.
2. **Проверка занятого порта (`port_in_use`):** подтверждена вживую — при занятом `:8081` скрипт вернул `exit_code=98`, `error_category="port_in_use"`, `port_released=false`, не запуская второй экземпляр `llama-server`.
3. **Проверка освобождения порта после тайм-аута:** в `base_p1_256k_full` при `--request-timeout 45` скрипт остановил `llama-server`, записал `error_category="timeout"`, `port_released=true`; `ss -tlnp` и `ps aux` подтвердили отсутствие процесса и свободный порт `:8081`.

## 6. Сравнение прогноза MemoryManager с фактической VRAM (GPU 0 · RTX 2060 SUPER)

Сравнение вывода `./build/engine plan` (после шага 3, `reserve=512 MiB`, без двойного учёта экспертов) с фактическими логами `common_moe_cache_fit` и пиками `nvidia-smi` из базовых прогонов:

| Сценарий / GPU 0 | Компонент | Прогноз Troxl, МиБ | Факт `llama-server`, МиБ | Отклонение (прогноз − факт), МиБ |
| --- | --- | ---: | ---: | ---: |
| `16K` `q8_0/q8_0`, `ub=512` (`base_p1_16k_short`) | Weights (trunk) | `2635` | `2362` | `+273` |
| `16K` `q8_0/q8_0`, `ub=512` | Context (KV + SSM) | `341` (`176 + 165`) | `325` | `+16` |
| `16K` `q8_0/q8_0`, `ub=512` | Compute / Scratch | `376` | `284` | `+92` |
| `16K` `q8_0/q8_0`, `ub=512` | MoE cache | `3648` | `3853` | `-205` |
| `16K` `q8_0/q8_0`, `ub=512` | Итого процесс (загрузка / пик с фоном `295`) | `7002` (без резерва `512`) | load `7344` / peak `7506` | `peak +209` к `(процесс+фон)` — покрыто резервом (`292` свободно) |
| `256K` `q4_0/q4_0`, `ub=128` (`base_p1_256k_short`) | Weights (trunk) | `2635` | `2362` | `+273` |
| `256K` `q4_0/q4_0`, `ub=128` | Context (KV + SSM) | `1662` (`1497 + 165`) | `2513` | **`-851`** |
| `256K` `q4_0/q4_0`, `ub=128` | Compute / Scratch | `412` | `719` | **`-307`** |
| `256K` `q4_0/q4_0`, `ub=128` | MoE cache | `2304` | `1380` | `+924` |
| `256K` `q4_0/q4_0`, `ub=128` | Итого процесс (загрузка / пик с фоном `145`) | `7015` (без резерва `512`) | load `7376` / peak `7572` | `peak +412` к `(процесс+фон)` — `--moe-cache-fit` скомпенсировал (`226` свободно) |

**Вывод:** на `16K` оценка `MemoryManager` консервативна и точна в пределах `~100–200 MiB`. На `256K` (`qwen4exp`) простая формула `kv + sqrt(ctx)` занижает `context` на `851 MiB` и `compute` на `307 MiB`, поэтому при ручном `--moe-cache-mib` требуется калибровка `qwen4exp` на `256K`; в текущем режиме `--moe-cache-fit` фактический кэш корректно сжимается до `1380 MiB`, оставляя `226 MiB` запаса на пике.

## 7. Multi-GPU, телеметрия PCIe, статус P2 и откат

### Живой вывод `./build/engine detect --pcie` (Linux-ПК, шаг 5)

```text
[GPU 0] NVIDIA GeForce RTX 2060 SUPER
  UUID:         GPU-af5e17e1-874d-8791-4460-c100728b4490
  PCI Bus ID:   0000:01:00.0
  VRAM:         7.38 GiB free / 7.61 GiB total
  Compute Cap:  SM 7.5 (Tensor Cores: yes)
  PCIe Link:    Gen3 x16
  PCIe Bench:   H2D=13.14 GB/s, D2H=13.17 GB/s
  Act Latency:  b=1 2.0 us, b=512 161.2 us
  P2P Status:   Single GPU
```

### Открытый чек-лист аппаратной проверки 2-GPU (ожидает райзер GTX 1660 Ti)

Логика ранжирования (независимо от порядка обнаружения), `-dev`/`-mg`/`--tensor-split`, оценка штрафа PCIe 3.0 x1, `capacity_benefit_note` и отбор победителя покрыты синтетическими unit-тестами (`planner_test`: permutation test, capacity benefit, single-GPU winner). Аппаратная проверка остаётся открытой до подключения GTX 1660 Ti 6 ГБ через PCIe 3.0 x1:

- [ ] Выполнить `./build/engine detect --pcie` с двумя GPU и зафиксировать `PCI Bus ID`, `H2D/D2H`, `P2P`/`StagedGPU2GPU` и задержки `b=1` / `b=512`.
- [ ] Выполнить `./build/engine plan` и проверить, что основной картой выбрана RTX 2060 Super независимо от порядка обнаружения.
- [ ] Сравнить по протоколу (`warmup=1, repeats=3`) 1-GPU+CPU против 2-GPU (`multi_gpu_prop_*`, `multi_gpu_asym_75_25`) на `16k_short`, `16k_long`, `256k_short`.
- [ ] Проверить фактическое размещение слоёв и пиковую VRAM по обеим картам в логах `llama-server` и `vram_peak_by_gpu_mib`.

### Статус P2

- Патч предзагрузки профиля экспертов `patches/0001-moe-cache-expert-profile.patch` уже применён в `llama.cpp`.
- Замеры времени ожидания передач и доли попаданий в MoE-кэш, а также отдельные CUDA-операции отложены до появления счётчиков backend и аппаратного профилирования на стенде с двумя GPU.

### Реестр коммитов и откат

| # | Коммит | Область | Проверка | Откат |
| --- | --- | --- | --- | --- |
| 1 | `7c0770f` | Protocol benchmark, классификация ошибок, гигиена портов, `docs/BASELINE_REPORT.md` | `6/6` `bench_e2e_test`, живые `16k_short`, `16k_long`, `256k_short`, `256k_full` timeout + `port_in_use` | `git revert 7c0770f` |
| 2 | `ba8c4ef` | `AutoTuner`: категории ошибок, OOM-only ретраи, дедупликация, журнал попыток | `5/5` CTest на Mac и ПК, 0 предупреждений | `git revert ba8c4ef` |
| 3 | `51cf04b` | `MemoryManager` и `PlacementPlanner`: покарточный бюджет, резерв, запрет сжатия контекста, pre-launch recheck | `5/5` CTest на Mac и ПК, сверка прогноза с фактом VRAM | `git revert 51cf04b` |
| 4 | `a26fe01` | Цели выбора профиля (`performance`/`interactive`/`long-request`/`balanced`), совместимость `schema_version: 2` (с загрузкой `v1`), диагностика `BenchRunner` | `5/5` CTest на Mac и ПК | `git revert a26fe01` |
| 5 | *(текущий)* | Multi-GPU `rank_gpus`, `HardwareProfiler::profile_all` с P2P/staged fallback, `pci_bus_id`, `-dev`/`-mg`, permutation/capacity/winner тесты | `5/5` CTest на Mac и ПК, живой `detect --pcie` и `plan` | `git revert <HEAD>` |

**Ограничения:** аппаратная проверка 2-GPU не проводилась (установлена только RTX 2060 SUPER); полный прогон `256k_full` (`245760` токенов) не завершался из-за ~28 минут prefill при `~145.5 tok/s`; `MonitorServer` по-прежнему читает существующие `schema_version: 1` профили без изменений.


