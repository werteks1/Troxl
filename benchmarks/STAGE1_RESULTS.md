# Этап 1: Потолок стокового `llama.cpp` против Strata на одной RTX 2060 SUPER

- **Стенд:** Ubuntu 24.04.5 LTS, AMD Ryzen 5 7500F (6 физ. ядер / 12 потоков), 30.8 GiB DDR5, NVIDIA GeForce RTX 2060 SUPER (8 GiB VRAM, SM 7.5, PCIe Gen3 x16).
- **Модель:** `Qwen4-35B-A3B-abliterated-UD-Q4_K_XL` (`qwen4exp`, 41 блок = 40 основных + 1 встроенный MTP `blk.40.nextn.*`, `full_attention_interval=4`, 256 экспертов / 8 активных; 20.44 GiB экспертов + 2.57 GiB trunk + 10.73 GiB PLE).
- **Закреплённый commit `llama.cpp`:** `5dc06f60e3f02e04ff3a571343f91a11529229d3`.
- **Эталон Strata:** `0.1.79` (CUDA 13), живой прогон на `:8080` на тех же 3 запросах.

---

## 1. Калибровка MoE-кэша (`moe-cache-tune.py`, `-c 16384 -ub 512 -lm dio -t 5 -tb 6`)

Снижение `-ub` с `2048` до `512` освободило ~1.5 GiB VRAM из compute-буферов и позволило увеличить `--moe-cache-mib` с `1999` до `4160 MiB`.

| `--moe-cache-mib` | `--moe-cache-cpu-share` | Измерено (tok/s) | Cache hit rate |
| ---: | ---: | ---: | ---: |
| 2048 | 0.00 | 33.8 | 79% |
| 2048 | 0.50 | 38.6 | 76% |
| 2048 | 0.95 | 47.1 | 70% |
| 4160 | 0.00 | 43.9 | 91% |
| 4160 | 0.50 | 45.2 | 89% |
| **4160** | **0.95** | **49.6** | **82%** |

Откалиброванная модель машины (ошибка фита `0.7%`):
- PCIe uploads: `10.5 GiB/s`, CPU-пул на промахах: `101.6 GiB/s` эффективных, `rest = 17.37 ms/tok` (теоретический потолок без спекуляции ~57.5 tok/s).
- Прогноз на прогретом кэше при `4160 MiB, share 0.95`: `51.2 tok/s`; при сжатии кэша до `1984 MiB`: `47.6 tok/s`; при `960 MiB`: `44.2 tok/s`.

---

## 2. Прямое сравнение со Strata на эталонных запросах (`bench_server_e2e.py`)

| Конфигурация | VRAM used | `run1` cold 512t (tok/s) | `run2` warm 512t (tok/s) | `run3` pp7K (tok/s) | Примечание |
| --- | ---: | ---: | ---: | ---: | --- |
| `llama-completion --moe-cache-fit` (дефолт v0.0) | ~6.5 GiB | 32.04 *(127t)* | — | — | `cpu-share=0.00`, `-ub 2048`, кэш 1999 MiB |
| `llama-bench --n-cpu-moe 32 -t 6` (статика v0.0) | ~7.4 GiB | 39.64 *(tg64)* | — | 301.7 *(pp256)* | 9 слоёв экспертов в VRAM |
| `llama-server` `tuned_16k` (`4160 MiB`, `share 0.95`) | 7356 MiB | 44.30 | 45.31 | 346.3 | Без спекуляции |
| `llama-server` `tuned_16k_phys` (`--cpu-range 1-5 --cpu-strict 1`) | 7356 MiB | 44.64 | 45.67 | — | Физические ядра `1..5` (без SMT) чуть быстрее |
| `llama-server` `spec_ngram` (`--spec-default` / `ngram-mod`) | 7356 MiB | 44.13 | 43.41 | — | Acceptance 5.9% — замедляет на свободной генерации |
| **`llama-server` `spec_mtp` (`--spec-type draft-mtp --spec-draft-n-max 2`)** | **6844 MiB** | **47.63** | **53.58** | — | **Встроенная MTP-голова `blk.40.nextn`, acceptance 52.7–63.6%, mean len 2.27, кэш 3544 MiB** |
| **Strata 0.1.79** (живой эталон `:8080`) | **7070 MiB** | **52.67** | **55.79** | **869.6** | `expert-profile` + async swap (70–72% hit), `--spec 2`, int8 prefill |

**Итог по decode:** на 100% стоковом `llama.cpp` без патчей скорость поднята с **32.04** до **53.58 tok/s** (+67%), разрыв со Strata на прогретом decode сократился с **23.8** до **2.2 tok/s** (4%).

---

## 3. Масштабирование длинного контекста (`64K → 256K`, `q8_0/q8_0`) и retrieval (`needle16k`)

Все прогоны выполнены с `-ngl 99 -cmoe --moe-cache-fit --moe-cache-cpu-share 0.95 -lm dio -ctk q8_0 -ctv q8_0 -fa on -ub 512 -b 2048 -np 1 -t 5 -tb 6 --cpu-range 1-5 --cpu-strict 1 --spec-type draft-mtp --spec-draft-n-max 2`. Входной промпт: `14 289` токенов с проверочным кодом `ZETA-7391-OMEGA` в середине.

| Контекст (`-c`) | Context VRAM (`fit`) | Compute VRAM | `--moe-cache-mib` | VRAM used / free | `pp14K` (tok/s) | `tg` (tok/s, ~52t) | Retrieval (`ZETA-7391-OMEGA`) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| **16K** (`spec_mtp`) | 325 MiB | 284 MiB | 3544 MiB | 6844 / 954 MiB | — | **53.58** *(warm 512t)* | — |
| **64K** (`ctx_64k`) | 1083 MiB | 444 MiB | 2626 MiB | 6848 / 950 MiB | **315.0** | 37.45 | **PASS** |
| **128K** (`ctx_128k`) | 2093 MiB | 514 MiB | 1546 MiB | 6844 / 954 MiB | **307.1** | 43.70 | **PASS** |
| **256K** (`ctx_256k`) | ~4114 MiB | ~600 MiB | 0 MiB *(отключён)* | 7610 / 188 MiB | **294.4** | **43.13** | **PASS** |

- **Все контексты до 256K включительно поместились на одной 8 ГБ RTX 2060 SUPER без OOM** и со 100% точным retrieval.
- Откалиброванный шаг расхода VRAM под контекст на `qwen4exp` (`q8_0/q8_0`):
  `context_mib(T) ≈ 160 + 15.8 * (T / 1024)` MiB (на 16K ≈ `325 MiB`, на 64K ≈ `1083 MiB`, на 128K ≈ `2093 MiB`, на 256K ≈ `4114 MiB`).

---

## 4. Выводы для Этапа 2 (C++ `MemoryManager`, `PlacementPlanner`, `AutoTuner`)

1. **Где остался реальный зазор со Strata (цели на Этап 4, если понадобятся):**
   - **Холодный старт decode** (`47.6` против `52.7 tok/s`): у Strata есть предзагрузка горячих экспертов из частотного профиля (`expert-profile`), у `llama.cpp` кэш стартует пустым.
   - **Длинный prefill** (`294–346` против `870 tok/s`): у Strata prefill работает на int8-ядрах GPU с заимствованием слотов кэша.
   - **Окно 256K:** в `llama.cpp` полный KV `256K` (~4.1 GiB) вытесняет MoE-кэш в 0; у Strata KV streaming оставляет 3 GiB кэша. (При подключении GTX 1660 Ti 6 GiB эта проблема также снимется за счёт +6 GiB VRAM.)
2. **Оптимальный профиль 1-GPU для C++ `PlacementPlanner` (Этап 2):**
   - Обязательно: `-cmoe`, `-lm dio`, `-fa on`, `-ctk q8_0 -ctv q8_0`, `-ub 512`, `--moe-cache-cpu-share 0.90..0.95`, физические ядра без SMT (`--cpu-range 1-5 --cpu-strict 1`, `-t 5 -tb 6`), и автоматическое включение `--spec-type draft-mtp --spec-draft-n-max 2` при наличии тензоров `*.nextn.*` в GGUF.
