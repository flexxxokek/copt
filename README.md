# copt

Учебный оптимизирующий компилятор для языка с Rust-подобным синтаксисом: фронтенд, семантический анализ, HIR/LIR, оптимизации `-O1` и генерация C-кода для `chibicc`.

## Сборка

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

CMake автоматически скачивает `chibicc` через `FetchContent` и собирает его в `build/chibicc/chibicc`. Для отключения загрузки можно использовать `-DCOPT_FETCH_CHIBICC=OFF`.

## Оптимизации (`-O1`)

- **HIR:** свёртка и распространение констант, локальное распространение копий, алгебраические упрощения, strength reduction (`* / %` на степень двойки), свёртка константных ветвлений, удаление недостижимых блоков, мёртвого кода и неиспользуемых объектов.
- **LIR:** liveness-анализ, удаление мёртвых инструкций, выбор физических регистров по частоте использования, сохранение вокруг вызовов только живых регистров, перекладывание домашних слотов и уменьшение кадра.

## `tools/copt.py`

Простой инструмент для быстрого тестирования проекта.

```bash
python3 tools/copt.py --help
```

### `analyze` — анализ эффективности оптимизаций

Компилирует один исходник с `-O0` и `-O1`, собирает и запускает оба варианта через `chibicc`, проверяет совпадение вывода/кода возврата и показывает сокращение IR, размеров кода/бинарника, время и ускорение.

```bash
python3 tools/copt.py analyze benchmarks/compute.copt
python3 tools/copt.py analyze --runs 10 --json benchmarks/compute.copt
python3 tools/copt.py analyze --static-only tests/programs/valid/recursion.copt
python3 tools/copt.py analyze tests/programs/valid/argv.copt -- foo -x bar
```

Можно короче: `python3 tools/copt.py benchmarks/compute.copt`.

### `test` — проверка через `chibicc`

Собирает и запускает все программы из `tests/programs/valid` в режимах `-O0` и `-O1`, сравнивает поведение и ожидаемые результаты.

```bash
python3 tools/copt.py test
```

### `compare` — пакетное сравнение

Сравнивает `-O0`/`-O1` для benchmark и всех valid-программ (или указанных файлов): размеры C/бинарников, время выполнения, ускорение.

```bash
python3 tools/copt.py compare
python3 tools/copt.py compare benchmarks/compute.copt
```

Общие флаги: `--build-dir <dir>` (по умолчанию `build`), `--chibicc <path>` (по умолчанию ищется `<build-dir>/chibicc/chibicc`, затем `.cache/chibicc/chibicc`; можно задать `BUILD_DIR` и `CHIBICC`).
