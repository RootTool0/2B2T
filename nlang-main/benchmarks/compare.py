#!/usr/bin/env python3
# --==:: N Language. ::==--
# Module: N -> Benchmarks -> compare

"""Build and compare the N, C++, Rust and Go benchmarks."""

import argparse
import ctypes
import multiprocessing
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from functools import partial
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMMON = HERE / "common"
ROOT = HERE.parent
LANGUAGES = {"n": "N", "cpp": "C++", "rust": "Rust", "go": "Go"}
SEED = b"Q"
CHECKSUMS = {
    "integer": 32214198701718336,
    "hash": 1590846917,
    "monte_carlo": 7851859,
    "sort": 1921525379363464014,
    "matrix": 548963869647,
    "gcd": 2500002,
    "sieve": 781002,
}


def find_nlang():
    name = "nlang.exe" if os.name == "nt" else "nlang"
    build = ROOT / "build"
    for directory in (build, build / "Release", build / "Debug", ROOT):
        if (directory / name).is_file():
            return str(directory / name)
    return "nlang"


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="list tasks and languages and exit")
    parser.add_argument("--tasks", nargs="+", choices=CHECKSUMS, default=list(CHECKSUMS))
    parser.add_argument(
        "--languages",
        nargs="+",
        choices=LANGUAGES,
        default=["n", "cpp", "rust"],
        help="languages to run (default: n cpp rust)",
    )
    parser.add_argument("--go", action="store_true", help="add Go to the selected languages")
    parser.add_argument("--runs", type=int, default=5, help="timed runs after warm-up (default: 5)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--kernel-only", action="store_true", help="measure thread CPU time in shared libraries")
    mode.add_argument("--both", action="store_true", help="measure kernels and whole programs separately")
    parser.add_argument("--native", action="store_true", help="target the host CPU in C++ and Rust")
    parser.add_argument("--nlang", default=find_nlang())
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--rustc", default="rustc")
    parser.add_argument("--go-bin", default="go", help="path to the Go compiler")
    args = parser.parse_args()

    if args.list:
        print("Tasks:", *CHECKSUMS)
        print("Languages:", *LANGUAGES)
        parser.exit()
    if args.runs < 1:
        parser.error("--runs must be positive")
    if args.go:
        args.languages.append("go")
    args.languages = list(dict.fromkeys(args.languages))
    args.tasks = list(dict.fromkeys(args.tasks))
    if "n" in args.languages and platform.system() not in ("Linux", "Windows"):
        parser.error("N targets Linux and Windows. Select other compilers with --languages cpp rust go.")
    return args


def compiler_commands(args):
    commands = {
        "n": [args.nlang, "--no-color", "-O4"],
        "cpp": [args.cxx, "-O3", "-ffp-contract=off"],
        "rust": [args.rustc, "-C", "opt-level=3"],
        "go": [args.go_bin, "build"],
    }
    if args.native:
        arm = platform.machine().lower() in ("aarch64", "arm64")
        commands["cpp"].append("-mcpu=native" if arm else "-march=native")
        commands["rust"].extend(["-C", "target-cpu=native"])

    needed = list(args.languages)
    if (args.kernel_only or args.both) and "n" in needed and "cpp" not in needed:
        # The C++ driver links N objects into shared libraries.
        needed.append("cpp")
    for lang in needed:
        command = commands[lang]
        compiler = shutil.which(command[0])
        if not compiler:
            raise RuntimeError(f"Cannot find {command[0]}. Check the compiler path or use --languages.")
        # Keep the executable name intact for rustup and clang++ symlinks.
        command[0] = os.path.abspath(compiler)
        flag = "version" if lang == "go" else "--version"
        version = subprocess.check_output([command[0], flag], text=True).splitlines()[0]
        if lang in args.languages:
            print(version, *command[1:], flush=True)
    if (args.kernel_only or args.both) and "go" in needed:
        cgo = subprocess.check_output([commands["go"][0], "env", "CGO_ENABLED"], text=True)
        if cgo.strip() != "1":
            raise RuntimeError(
                "Go kernels require CGO_ENABLED=1 and a C compiler. "
                "Run whole programs by omitting --both and --kernel-only."
            )
    return commands


def compile_to(directory, command):
    subprocess.run(command, cwd=directory, check=True, stdout=subprocess.DEVNULL)


def build_native(task, lang, commands, directory, kernel_only, target):
    ext = "rs" if lang == "rust" else lang
    source = directory / f"{task}.{ext}"
    body = (HERE / task / f"kernel.{ext}").read_text(encoding="utf-8")
    parts = []
    if lang == "cpp":
        linkage = 'extern "C"' if kernel_only else "static"
        if kernel_only and os.name == "nt":
            linkage += " __declspec(dllexport)"
        parts.extend(["#include <cstdint>", "#define BENCHMARK " + linkage])
    if task not in ("gcd", "sieve"):
        parts.append((COMMON / f"next.{ext}").read_text(encoding="utf-8"))
    if lang == "rust" and kernel_only:
        parts.append("#[no_mangle]")
    parts.append(body)
    if not kernel_only:
        parts.append((COMMON / f"main.{ext}").read_text(encoding="utf-8"))
    source.write_text("\n".join(parts), encoding="utf-8")

    command = commands[lang].copy()
    if kernel_only:
        if lang == "n":
            obj = source.with_suffix(".obj" if os.name == "nt" else ".o")
            compile_to(directory, [*command, "-c", source, "-o", obj])
            command = [commands["cpp"][0], "-shared"]
            if os.name == "nt":
                command.append("-Wl,/EXPORT:kernel")
            source = obj
        elif lang == "cpp":
            command.append("-dynamiclib" if sys.platform == "darwin" else "-shared")
            if os.name != "nt":
                command.append("-fPIC")
        else:
            command.append("--crate-type=cdylib")
    compile_to(directory, [*command, source, "-o", target])


def build_go_program(task, command, directory, target):
    # Go requires all named source files to be in one directory.
    shutil.copyfile(HERE / task / "kernel.go", directory / "kernel.go")
    for name in ("next.go", "main.go"):
        shutil.copyfile(COMMON / name, directory / name)
    compile_to(directory, [*command, "-o", target, "main.go", "next.go", "kernel.go"])


def build_go_library(tasks, command, directory, target):
    # One shared library keeps a single Go runtime in the measurement process.
    shutil.copyfile(COMMON / "next.go", directory / "next.go")
    entry = ["package main", 'import "C"', "func main() {}"]
    files = ["main.go", "next.go"]
    for task in tasks:
        body = (HERE / task / "kernel.go").read_text(encoding="utf-8")
        name = f"{task}.go"
        (directory / name).write_text(body.replace("func kernel(", f"func {task}("), encoding="utf-8")
        files.append(name)
        entry.append(f"""//export bench_{task}
func bench_{task}(seed C.longlong) C.longlong {{
    return C.longlong({task}(int64(seed)))
}}""")
    (directory / "main.go").write_text("\n\n".join(entry) + "\n", encoding="utf-8")
    compile_to(directory, [*command, "-buildmode=c-shared", "-o", target, *files])


def build_suite(args, commands, path, kernel_only):
    suffix = ".exe" if os.name == "nt" else ""
    if kernel_only:
        suffix = {"win32": ".dll", "darwin": ".dylib"}.get(sys.platform, ".so")
    binaries = {task: {} for task in args.tasks}
    for lang in args.languages:
        directory = path / lang
        directory.mkdir()
        if lang == "go" and kernel_only:
            library = directory / ("bench_go" + suffix)
            build_go_library(args.tasks, commands[lang], directory, library)
            for task in args.tasks:
                binaries[task][lang] = library
            continue
        for task in args.tasks:
            target = directory / f"{lang}_{task}{suffix}"
            if lang == "go":
                build_go_program(task, commands[lang], directory, target)
            else:
                build_native(task, lang, commands, directory, kernel_only, target)
            binaries[task][lang] = target
    return binaries


def check_result(task, lang, result):
    expected = CHECKSUMS[task]
    if isinstance(result, bytes):
        # Programs print each checksum as two signed 32-bit words.
        high = expected >> 32
        low = ctypes.c_int32(expected).value
        expected = f"{high} {low}".encode()
        result = result.rstrip(b"\r\n")
    if result != expected:
        raise RuntimeError(f"{task} ({LANGUAGES[lang]}): expected {expected!r}, got {result!r}")


def measure(binaries, languages, runs, kernel_only):
    clock = time.thread_time_ns if kernel_only else time.perf_counter_ns
    print(f"{'Task':<14}" + "".join(f"{LANGUAGES[lang] + ' ms':>12}" for lang in languages), flush=True)
    libraries = {}
    for task, programs in binaries.items():
        runners = {}
        for lang, program in programs.items():
            if kernel_only:
                if program not in libraries:
                    libraries[program] = ctypes.CDLL(str(program))
                name = "bench_" + task if lang == "go" else "kernel"
                func = libraries[program][name]
                func.argtypes = [ctypes.c_int64]
                func.restype = ctypes.c_int64
                runners[lang] = partial(func, SEED[0])
            else:
                runners[lang] = partial(subprocess.check_output, [program], input=SEED)
            check_result(task, lang, runners[lang]())

        samples = {lang: [] for lang in languages}
        for repeat in range(runs):
            first = repeat % len(languages)
            for lang in languages[first:] + languages[:first]:
                start = clock()
                result = runners[lang]()
                elapsed = clock() - start
                check_result(task, lang, result)
                samples[lang].append(elapsed / 1e6)
        row = "".join(f"{statistics.median(samples[lang]):12.2f}" for lang in languages)
        print(f"{task:<14}{row}", flush=True)


def main():
    args = parse_args()
    print(platform.platform(), flush=True)
    commands = compiler_commands(args)
    print(f"Median of {args.runs} timed runs after warm-up", flush=True)
    modes = [True, False] if args.both else [args.kernel_only]
    for kernel_only in modes:
        mode = "Kernels, thread CPU time" if kernel_only else "Whole processes with I/O, elapsed time"
        print(f"\n{mode}", flush=True)
        with tempfile.TemporaryDirectory(prefix="neru-bench-") as temp:
            binaries = build_suite(args, commands, Path(temp), kernel_only)
            if kernel_only:
                # Worker exit releases DLL locks on Windows and stops the Go runtime.
                worker = multiprocessing.get_context("spawn").Process(
                    target=measure, args=(binaries, args.languages, args.runs, True)
                )
                worker.start()
                worker.join()
                if worker.exitcode:
                    raise RuntimeError(f"Kernel measurements failed (exit code {worker.exitcode}).")
            else:
                measure(binaries, args.languages, args.runs, False)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(f"Benchmark failed: {error}")
