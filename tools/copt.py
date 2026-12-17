#!/usr/bin/env python3
"""Единая утилита проекта copt: test, compare и analyze.

Команды:
    test     — скомпилировать все корректные программы через chibicc в режимах
               -O0 и -O1, запустить и проверить ожидаемые результаты.
    compare  — сравнить -O0/-O1 для набора программ (размеры C/бинарников,
               время выполнения, ускорение).
    analyze  — подробный анализ эффективности оптимизаций для одного исходника
               (статические метрики --compare, замеры времени, проверка
               эквивалентности поведения, опционально JSON).

Примеры:
    python3 tools/copt.py test
    python3 tools/copt.py compare
    python3 tools/copt.py compare benchmarks/compute.copt
    python3 tools/copt.py analyze benchmarks/compute.copt
    python3 tools/copt.py analyze --runs 10 --json benchmarks/compute.copt
    python3 tools/copt.py analyze tests/programs/valid/argv.copt -- foo -x bar
"""

from __future__ import annotations

import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, NoReturn


ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BUILD_DIR = Path(os.environ.get("BUILD_DIR", ROOT / "build"))
DEFAULT_RUNTIME = ROOT / "runtime"
VALID_PROGRAMS_DIR = ROOT / "tests" / "programs" / "valid"
BENCHMARKS_DIR = ROOT / "benchmarks"

TABLE_ROW_RE = re.compile(
    r"^\s*([a-z_]+)\s+(\d+)\s+(\d+)\s+(-?\d+(?:\.\d+)?%|n/a)\s*$"
)
PASS_RE = re.compile(r"([a-z_]+)=(\d+)(?:\s*->\s*(\d+))?")


def die(message: str, code: int = 2) -> NoReturn:
    print(f"ошибка: {message}", file=sys.stderr)
    raise SystemExit(code)


def run_checked(
    command: list[str],
    *,
    cwd: Path | None = None,
    capture: bool = True,
) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(
        command,
        cwd=str(cwd) if cwd is not None else None,
        stdout=subprocess.PIPE if capture else None,
        stderr=subprocess.PIPE if capture else None,
        text=True,
    )
    if result.returncode != 0:
        details = (result.stderr or result.stdout or "").strip()
        die(
            f"команда завершилась с кодом {result.returncode}: "
            f"{' '.join(command)}"
            + (f"\n{details}" if details else "")
        )
    return result


def resolve_chibicc(args: argparse.Namespace) -> Path:
    if args.chibicc is not None:
        return args.chibicc
    env_path = os.environ.get("CHIBICC")
    if env_path:
        return Path(env_path)
    built = args.build_dir / "chibicc" / "chibicc"
    if built.is_file():
        return built
    legacy = ROOT / ".cache" / "chibicc" / "chibicc"
    if legacy.is_file():
        return legacy
    return built


def check_tools(cli: Path, chibicc: Path, *, need_chibicc: bool) -> None:
    if not cli.is_file():
        die(f"CLI компилятора не найден: {cli} (соберите проект)")
    if need_chibicc and not chibicc.is_file():
        die(
            f"chibicc не найден: {chibicc} "
            "(соберите проект: CMake скачает и соберёт chibicc, "
            "либо укажите --chibicc/CHIBICC)"
        )


def parse_compare_output(
    text: str,
) -> tuple[dict[str, dict[str, Any]], dict[str, dict[str, Any]]]:
    metrics: dict[str, dict[str, Any]] = {}
    passes: dict[str, dict[str, Any]] = {"HIR": {}, "LIR": {}}

    for line in text.splitlines():
        row = TABLE_ROW_RE.match(line)
        if row:
            name, before, after, change = row.groups()
            metrics[name] = {
                "before": int(before),
                "after": int(after),
                "change_percent": None if change == "n/a" else float(change[:-1]),
            }
            continue

        if line.startswith("HIR passes"):
            section = "HIR"
        elif line.startswith("LIR passes"):
            section = "LIR"
        else:
            continue
        for key, left, right in PASS_RE.findall(line):
            if right:
                passes[section][key] = {"before": int(left), "after": int(right)}
            else:
                passes[section][key] = {"value": int(left)}
    return metrics, passes


def generate_and_compile(
    source: Path,
    name: str,
    cli: Path,
    chibicc: Path,
    runtime: Path,
    mode_dir: Path,
    opt_level: int,
) -> tuple[Path, str]:
    mode_dir.mkdir(parents=True, exist_ok=True)
    c_path = mode_dir / f"{name}.c"
    binary_path = mode_dir / name

    generated = run_checked([str(cli), f"-O{opt_level}", "--c", str(source)])
    c_path.write_text(generated.stdout, encoding="utf-8")

    run_checked(
        [
            str(chibicc),
            "-o",
            str(binary_path),
            f"-I{runtime}",
            str(c_path),
            str(runtime / "vm_runtime.c"),
        ]
    )
    return binary_path, generated.stdout


def execute(
    binary: Path,
    program_args: list[str],
    runs: int,
    warmup: int,
) -> dict[str, Any]:
    cwd = binary.parent
    command = [f"./{binary.name}", *program_args]

    for _ in range(warmup):
        subprocess.run(
            command,
            cwd=str(cwd),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )

    durations_ns: list[int] = []
    stdout = b""
    stderr = b""
    exit_code = 0
    for index in range(runs):
        start = time.perf_counter_ns()
        result = subprocess.run(
            command,
            cwd=str(cwd),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        end = time.perf_counter_ns()
        durations_ns.append(end - start)
        if index == 0:
            stdout = result.stdout
            stderr = result.stderr
            exit_code = result.returncode

    return {
        "exit_code": exit_code,
        "stdout": stdout,
        "stderr": stderr,
        "durations_ms": [ns / 1_000_000 for ns in durations_ns],
        "median_ms": statistics.median(durations_ns) / 1_000_000,
        "min_ms": min(durations_ns) / 1_000_000,
    }


def outputs_equal(run0: dict[str, Any], run1: dict[str, Any]) -> bool:
    return (
        run0["exit_code"] == run1["exit_code"]
        and run0["stdout"] == run1["stdout"]
        and run0["stderr"] == run1["stderr"]
    )


# ------------------------------- analyze ----------------------------------


def analyze_source(
    source: Path,
    cli: Path,
    chibicc: Path,
    runtime: Path,
    *,
    runs: int,
    warmup: int,
    static_only: bool,
    program_args: list[str],
) -> dict[str, Any]:
    if not source.is_file():
        die(f"исходник не найден: {source}")
    check_tools(cli, chibicc, need_chibicc=not static_only)

    source = source.resolve()
    name = source.stem

    compare_result = run_checked([str(cli), "--compare", str(source)])
    metrics, passes = parse_compare_output(compare_result.stdout)
    if not metrics:
        die(f"не удалось разобрать вывод --compare для {source}")

    analysis: dict[str, Any] = {
        "source": str(source),
        "name": name,
        "modes": {"O0": {}, "O1": {}},
        "metrics": metrics,
        "passes": passes,
        "runtime": None,
        "binary": None,
        "equivalent": None,
    }

    if static_only:
        analysis["verdict"] = "статический анализ (запуск отключён)"
        return analysis

    with tempfile.TemporaryDirectory(prefix="copt_analysis_") as temp:
        work_dir = Path(temp)
        binary0, generated0 = generate_and_compile(
            source, name, cli, chibicc, runtime, work_dir / "O0", 0
        )
        binary1, generated1 = generate_and_compile(
            source, name, cli, chibicc, runtime, work_dir / "O1", 1
        )

        run0 = execute(binary0, program_args, runs, warmup)
        run1 = execute(binary1, program_args, runs, warmup)
        equivalent = outputs_equal(run0, run1)

        speedup = (
            run0["median_ms"] / run1["median_ms"]
            if run1["median_ms"] > 0
            else None
        )
        binary0_size = binary0.stat().st_size
        binary1_size = binary1.stat().st_size

        analysis["modes"]["O0"] = {
            "c_bytes": len(generated0.encode("utf-8")),
            "binary_bytes": binary0_size,
            "median_ms": run0["median_ms"],
            "min_ms": run0["min_ms"],
            "durations_ms": run0["durations_ms"],
            "exit_code": run0["exit_code"],
        }
        analysis["modes"]["O1"] = {
            "c_bytes": len(generated1.encode("utf-8")),
            "binary_bytes": binary1_size,
            "median_ms": run1["median_ms"],
            "min_ms": run1["min_ms"],
            "durations_ms": run1["durations_ms"],
            "exit_code": run1["exit_code"],
        }
        analysis["runtime"] = {
            "runs": runs,
            "warmup": warmup,
            "speedup": speedup,
            "args": program_args,
        }
        analysis["binary"] = {
            "O0_bytes": binary0_size,
            "O1_bytes": binary1_size,
            "change_percent": (
                100.0 * (binary1_size - binary0_size) / binary0_size
                if binary0_size
                else None
            ),
        }
        analysis["equivalent"] = equivalent

        if not equivalent:
            verdict = (
                "ОШИБКА: поведение -O0 и -O1 различается "
                f"(exit {run0['exit_code']} vs {run1['exit_code']})"
            )
        elif speedup is not None and speedup >= 1.10:
            verdict = f"оптимизации эффективны: ускорение {speedup:.2f}x"
        elif speedup is not None and speedup >= 1.02:
            verdict = (
                f"небольшое ускорение {speedup:.2f}x (шум на коротком запуске)"
            )
        else:
            verdict = (
                "выигрыш по времени в пределах шума; "
                "смотрите статические метрики"
            )
        analysis["verdict"] = verdict
    return analysis


def format_number(value: int | float) -> str:
    if isinstance(value, int):
        return str(value)
    return f"{value:.2f}"


def print_analysis(analysis: dict[str, Any]) -> None:
    metrics = analysis["metrics"]

    print(f"Исходник: {analysis['source']}")
    print()
    print(f"{'метрика':<18} {'-O0':>10} {'-O1':>10} {'изменение':>12}")
    print("-" * 54)

    def row(label: str, before: int | float, after: int | float) -> None:
        change = (
            f"{100.0 * (after - before) / before:+.1f}%" if before else "n/a"
        )
        print(
            f"{label:<18} {format_number(before):>10} "
            f"{format_number(after):>10} {change:>12}"
        )

    order = [
        ("HIR-операции", "hir_operations"),
        ("HIR-объекты", "hir_objects"),
        ("HIR-блоки", "hir_blocks"),
        ("LIR-инструкции", "lir_instructions"),
        ("LIR-vreg'и", "lir_vregs"),
        ("физические рег.", "lir_physical"),
        ("spill-рег.", "lir_spilled"),
        ("сохранения вызов", "lir_call_saves"),
        ("байты кадра", "frame_bytes"),
        ("строки C", "c_lines"),
        ("байты C", "c_bytes"),
    ]
    for label, key in order:
        if key in metrics:
            item = metrics[key]
            row(label, item["before"], item["after"])

    if analysis["binary"] is not None:
        row(
            "байты бинарника",
            analysis["binary"]["O0_bytes"],
            analysis["binary"]["O1_bytes"],
        )

    if analysis["runtime"] is not None:
        runtime = analysis["runtime"]
        print()
        print(
            f"Время выполнения (медиана из {runtime['runs']} запусков, "
            f"прогрев {runtime['warmup']}):"
        )
        row(
            "время, мс",
            analysis["modes"]["O0"]["median_ms"],
            analysis["modes"]["O1"]["median_ms"],
        )
        speedup = runtime["speedup"]
        print(
            f"Ускорение: {speedup:.2f}x"
            if speedup is not None
            else "Ускорение: n/a"
        )
        print(
            "Эквивалентность -O0/-O1: "
            + (
                "OK (stdout, stderr и код возврата совпадают)"
                if analysis["equivalent"]
                else "FAIL (поведение различается)"
            )
        )

    passes = analysis.get("passes", {})
    hir_passes = passes.get("HIR", {})
    lir_passes = passes.get("LIR", {})
    useful_hir = [
        f"{key}={value.get('value', value.get('after'))}"
        for key, value in hir_passes.items()
        if value.get("value", value.get("after", 0)) > 0
    ]
    useful_lir = [
        (
            f"{key}: {value['before']}->{value['after']}"
            if "before" in value
            else f"{key}={value['value']}"
        )
        for key, value in lir_passes.items()
        if ("before" in value and value["before"] != value["after"])
        or value.get("value", 0) > 0
    ]
    if useful_hir or useful_lir:
        print()
        if useful_hir:
            print("HIR-проходы: " + ", ".join(useful_hir))
        if useful_lir:
            print("LIR-проходы: " + ", ".join(useful_lir))

    print()
    print("Итог: " + analysis["verdict"])


def cmd_analyze(args: argparse.Namespace, program_args: list[str]) -> int:
    cli = args.build_dir / "copt_frontend_cli"
    analysis = analyze_source(
        args.source,
        cli,
        resolve_chibicc(args),
        DEFAULT_RUNTIME,
        runs=args.runs,
        warmup=args.warmup,
        static_only=args.static_only,
        program_args=program_args,
    )

    if args.json:
        print(json.dumps(analysis, ensure_ascii=False, indent=2, default=str))
    else:
        print_analysis(analysis)

    if analysis.get("equivalent") is False:
        return 1
    return 0


# ------------------------------- compare ----------------------------------


def default_compare_files() -> list[Path]:
    files: list[Path] = []
    for directory in (BENCHMARKS_DIR, VALID_PROGRAMS_DIR):
        if directory.is_dir():
            files.extend(sorted(directory.glob("*.copt")))
    return files


def cmd_compare(args: argparse.Namespace) -> int:
    cli = args.build_dir / "copt_frontend_cli"
    chibicc = resolve_chibicc(args)
    check_tools(cli, chibicc, need_chibicc=True)

    files = [Path(item) for item in args.files] if args.files else default_compare_files()
    files = [path.resolve() for path in files]
    if not files:
        die("нет .copt-файлов для сравнения")
    for path in files:
        if not path.is_file():
            die(f"исходник не найден: {path}")

    print(
        f"{'program':<18} {'C0':>8} {'C1':>8} {'bin0':>8} {'bin1':>8} "
        f"{'ms_O0':>9} {'ms_O1':>9} {'speedup':>8} result"
    )

    failed = False
    with tempfile.TemporaryDirectory(prefix="copt_compare_") as temp:
        work_dir = Path(temp)
        for index, source in enumerate(files):
            name = source.stem
            case_dir = work_dir / str(index)
            binary0, generated0 = generate_and_compile(
                source, name, cli, chibicc, DEFAULT_RUNTIME,
                case_dir / "O0", 0,
            )
            binary1, generated1 = generate_and_compile(
                source, name, cli, chibicc, DEFAULT_RUNTIME,
                case_dir / "O1", 1,
            )

            c0 = len(generated0.encode("utf-8"))
            c1 = len(generated1.encode("utf-8"))
            bin0 = binary0.stat().st_size
            bin1 = binary1.stat().st_size

            run0 = execute(binary0, [], args.runs, args.warmup)
            run1 = execute(binary1, [], args.runs, args.warmup)
            equal = outputs_equal(run0, run1)

            time0 = run0["median_ms"]
            time1 = run1["median_ms"]
            speedup = time0 / time1 if time1 > 0 else None
            speedup_text = f"{speedup:.2f}x" if speedup is not None else "n/a"
            result = "OK" if equal else f"MISMATCH(exit {run0['exit_code']}/{run1['exit_code']})"
            if not equal:
                failed = True

            print(
                f"{name:<18} {c0:>8} {c1:>8} {bin0:>8} {bin1:>8} "
                f"{time0:>9.2f} {time1:>9.2f} {speedup_text:>8} {result}"
            )

    if failed:
        print("some programs differ between -O0 and -O1", file=sys.stderr)
        return 1
    return 0


# --------------------------------- test -----------------------------------


def cmd_test(args: argparse.Namespace) -> int:
    cli = args.build_dir / "copt_frontend_cli"
    chibicc = resolve_chibicc(args)
    check_tools(cli, chibicc, need_chibicc=True)

    if not VALID_PROGRAMS_DIR.is_dir():
        die(f"каталог с корректными программами не найден: {VALID_PROGRAMS_DIR}")
    sources = sorted(VALID_PROGRAMS_DIR.glob("*.copt"))
    if not sources:
        die(f"нет .copt-программ в {VALID_PROGRAMS_DIR}")

    with tempfile.TemporaryDirectory(prefix="copt_test_") as temp:
        work_dir = Path(temp)
        binaries: dict[str, dict[int, Path]] = {}
        for source in sources:
            name = source.stem
            binaries[name] = {}
            for opt in (0, 1):
                binary, _ = generate_and_compile(
                    source, name, cli, chibicc, DEFAULT_RUNTIME,
                    work_dir / f"O{opt}", opt,
                )
                binaries[name][opt] = binary
            print(f"compiled {name}.c with chibicc (-O0 and -O1)")

        def run_pair(name: str, program_args: list[str] | None = None) -> tuple[dict[str, Any], dict[str, Any]]:
            run0 = execute(binaries[name][0], program_args or [], 1, 0)
            run1 = execute(binaries[name][1], program_args or [], 1, 0)
            if not outputs_equal(run0, run1):
                die(f"{name}: поведение -O0 и -O1 различается")
            return run0, run1

        def decoded_output(run: dict[str, Any]) -> str:
            return run["stdout"].decode("utf-8", errors="replace").rstrip("\n")

        checked: set[str] = set()

        for name, expected in (
            ("hello", "Hello, Lab02!"),
            ("recursion", "fib(10) = 55"),
        ):
            if name not in binaries:
                continue
            run0, run1 = run_pair(name)
            output0 = decoded_output(run0)
            output1 = decoded_output(run1)
            if output1 != expected:
                die(f"{name}: неожиданный вывод: {output1!r}")
            if output0 != output1:
                die(f"{name}: вывод -O0 и -O1 различается")
            print(f"{name}: {output1}")
            checked.add(name)

        if "argv" in binaries:
            run0, run1 = run_pair("argv", ["foo", "-x", "bar"])
            output1 = decoded_output(run1)
            if run0["stdout"] != run1["stdout"]:
                die("argv: вывод -O0 и -O1 различается")
            lines = output1.splitlines()
            if "[1] foo" not in lines or "[2] -x" not in lines:
                die(f"argv: неожиданный вывод: {output1!r}")
            print("argv: OK")
            checked.add("argv")

        expected_exits = {
            "nested_arrays": 37,
            "control_flow": 10,
            "multi_args": 6,
            "address_taken": 7,
            "zero_args": 42,
        }
        for name, expected in expected_exits.items():
            if name not in binaries:
                continue
            run0, run1 = run_pair(name)
            if run0["exit_code"] != run1["exit_code"]:
                die(f"{name}: код возврата -O0 и -O1 различается")
            if run1["exit_code"] != expected:
                die(
                    f"{name}: неожиданный код возврата {run1['exit_code']}, "
                    f"ожидался {expected}"
                )
            print(
                f"{name}: exit={run1['exit_code']} "
                f"(-O0={run0['exit_code']}, -O1={run1['exit_code']})"
            )
            checked.add(name)

        for name in sorted(set(binaries) - checked):
            run0, run1 = run_pair(name)
            print(
                f"{name}: exit={run1['exit_code']} "
                f"(-O0={run0['exit_code']}, -O1={run1['exit_code']})"
            )

    print("all chibicc checks passed for -O0 and -O1")
    return 0


# --------------------------------- main -----------------------------------


def add_common_options(parser: argparse.ArgumentParser) -> None:
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=DEFAULT_BUILD_DIR,
        help=f"каталог сборки (по умолчанию: {DEFAULT_BUILD_DIR})",
    )
    parser.add_argument(
        "--chibicc",
        type=Path,
        default=None,
        help=(
            "путь к chibicc (по умолчанию: <build-dir>/chibicc/chibicc, "
            "затем .cache/chibicc/chibicc; можно задать CHIBICC=...)"
        ),
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Единая утилита проекта copt: проверка через chibicc, "
            "сравнение и анализ эффективности оптимизаций."
        )
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    analyze = subparsers.add_parser(
        "analyze",
        help="подробный анализ эффективности оптимизаций для одного исходника",
    )
    add_common_options(analyze)
    analyze.add_argument("source", type=Path, help="исходный файл .copt")
    analyze.add_argument(
        "--runs",
        type=int,
        default=5,
        help="число замеров времени на режим (по умолчанию: 5)",
    )
    analyze.add_argument(
        "--warmup",
        type=int,
        default=1,
        help="число прогревочных запусков (по умолчанию: 1)",
    )
    analyze.add_argument(
        "--static-only",
        action="store_true",
        help="только статические метрики, без сборки и запуска",
    )
    analyze.add_argument(
        "--json",
        action="store_true",
        help="вывести результат в формате JSON",
    )

    compare = subparsers.add_parser(
        "compare",
        help="сравнить -O0/-O1 для набора программ",
    )
    add_common_options(compare)
    compare.add_argument(
        "files",
        nargs="*",
        help="файлы .copt (по умолчанию benchmark и все valid-программы)",
    )
    compare.add_argument(
        "--runs",
        type=int,
        default=1,
        help="число замеров времени на режим (по умолчанию: 1)",
    )
    compare.add_argument(
        "--warmup",
        type=int,
        default=0,
        help="число прогревочных запусков (по умолчанию: 0)",
    )

    test = subparsers.add_parser(
        "test",
        help="проверить все корректные программы через chibicc в -O0 и -O1",
    )
    add_common_options(test)
    return parser


def main() -> int:
    raw_args = sys.argv[1:]
    program_args: list[str] = []
    if "--" in raw_args:
        separator = raw_args.index("--")
        program_args = raw_args[separator + 1 :]
        raw_args = raw_args[:separator]

    # Удобство: `copt.py file.copt` эквивалентно `copt.py analyze file.copt`.
    if (
        raw_args
        and not raw_args[0].startswith("-")
        and raw_args[0] not in {"analyze", "compare", "test"}
        and Path(raw_args[0]).exists()
    ):
        raw_args = ["analyze", *raw_args]

    parser = build_parser()
    args = parser.parse_args(raw_args)

    if args.command == "test":
        if program_args:
            die("аргументы после -- поддерживаются только командой analyze")
        return cmd_test(args)
    if args.command == "compare":
        if args.runs <= 0:
            die("--runs должно быть положительным")
        if args.warmup < 0:
            die("--warmup не может быть отрицательным")
        if program_args:
            die("аргументы после -- поддерживаются только командой analyze")
        return cmd_compare(args)

    if args.runs <= 0:
        die("--runs должно быть положительным")
    if args.warmup < 0:
        die("--warmup не может быть отрицательным")
    return cmd_analyze(args, program_args)


if __name__ == "__main__":
    raise SystemExit(main())
