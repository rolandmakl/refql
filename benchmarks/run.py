"""Run in the tools container. All generated data stays below the CMake binary directory."""
import csv
import json
import platform
import statistics
import subprocess
import sys
from pathlib import Path


def command(*args):
    subprocess.run(args, check=True)


def report(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n")
    print(path, flush=True)


def measured(tree, *args):
    result = tree / "time.txt"
    command("/usr/bin/time", "-o", result, "-f", "%e %M", *args)
    seconds, rss = result.read_text().split()
    return {"seconds": float(seconds), "peak_kib": int(rss)}


def compilation(tree, backend):
    command("cmake", "--build", tree, "--parallel", "3", "--target", f"refql_{backend}_mapping")
    results = []
    for case in ("driver", "metadata", "mapping", "crud", "typed", "dynamic", "grouped"):
        for width in ([0] if case == "driver" else [5, 20, 100]):
            name = f"probe_{backend}_{case}_{width}"
            out = tree / "benchmarks"
            objects = out / "CMakeFiles" / (name + ".dir") / "compile"
            build = ["cmake", "--build", tree, "--parallel", "1", "--target", name]
            # Invalidate just this probe, preserving the prebuilt library.
            probe = objects / "probe.cpp.o"
            probe.unlink(missing_ok=True)
            (objects / "main.cpp.o").unlink(missing_ok=True)
            clean = measured(tree, *build)
            probe.unlink()
            incremental = measured(tree, *build)
            results.append(dict(case=case, fields=width, clean=clean, incremental=incremental,
                                object_bytes=probe.stat().st_size, executable_bytes=(out / name).stat().st_size))
    report(tree / "compilation.json", results)


def pmr_report(tree):
    cases = {}
    with (tree / "pmr.csv").open(newline="") as stream:
        for row in csv.DictReader(stream):
            cases.setdefault((row["shape"], row["case"]), []).append(row)
    summary = []
    for (shape, case), rows in sorted(cases.items()):
        build = [int(row["build_ns"]) for row in rows]
        destroy = [int(row["destroy_ns"]) for row in rows]
        total = [a + b for a, b in zip(build, destroy)]
        memory = {key: int(value) if value else None for key, value in rows[0].items()
                  if key not in ("shape", "case", "repeat", "build_ns", "destroy_ns")}
        summary.append(dict(shape=shape, case=case, repeats=len(rows), **memory,
                            build_ns=statistics.median(build), destroy_ns=statistics.median(destroy),
                            total_ns=statistics.median(total)))
    report(tree / "pmr.json", summary)


def postgres_key_groups(tree, operation):
    target = f"bench_postgres_{operation}"
    command("cmake", "--build", tree, "--parallel", "3", "--target", target)
    for rows in (1000, 10000, 50000, 100000, 1000000):
        command(tree / "benchmarks" / target, str(rows),
                "--benchmark_enable_random_interleaving=true", "--benchmark_repetitions=7",
                "--benchmark_report_aggregates_only=true", "--benchmark_out_format=json",
                f"--benchmark_out={tree / f'{operation}-{rows}.json'}")


def postgres_streams(tree):
    command("cmake", "--build", tree, "--parallel", "3", "--target", "bench_postgres_stream")
    exe = tree / "benchmarks" / "bench_postgres_stream"
    for shape in ("small", "blob"):
        command(exe, shape, "--benchmark_enable_random_interleaving=true", "--benchmark_repetitions=9",
                "--benchmark_report_aggregates_only=true", "--benchmark_out_format=json",
                f"--benchmark_out={tree / f'stream-{shape}.json'}")
        memory = {}
        for mode in ("own", "view"):
            for setting in (1, 16, 64, 256, 1024, "64-wait12us"):
                name = f"prepared/{mode}/{setting}"
                memory[name] = measured(tree, exe, shape, f"--benchmark_filter=^stream/{name}/")
        report(tree / f"stream-{shape}-memory.json", memory)


def runtime(tree, backend):
    command("cmake", "--build", tree, "--parallel", "3", "--target", f"bench_{backend}")
    exe = tree / "benchmarks" / f"bench_{backend}"
    for storage in (["memory", "file"] if backend == "sqlite" else ["server"]):
        prefix = f"{backend}-{storage}"
        command(exe, storage, "--benchmark_min_time=0.02s", "--benchmark_repetitions=3",
                "--benchmark_out_format=json", f"--benchmark_out={tree / prefix}.json")
        sizes = {mode: measured(tree, exe, storage, mode)
                 for mode in ("fixture", "eager", "stream", "first")}
        if backend == "postgres":
            for case in ("api/sequential", "api/pipelined", "native/sequential", "native/pipelined", "api/count"):
                sizes[f"pipeline/{case}"] = measured(tree, exe, storage, f"--benchmark_filter=^pipeline/{case}/10000/")
        report(tree / (prefix + "-memory.json"), sizes)


if __name__ == "__main__":
    tree = Path(sys.argv[1]).resolve()
    backend, action = sys.argv[2:]
    cpu = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
                if line.startswith("model name")), "unknown")
    commands = json.loads((tree / "compile_commands.json").read_text())
    flags = {}
    for entry in commands:
        source = Path(entry["file"]).relative_to(Path.cwd())
        line = entry["command"]
        if "probe_" in line and f"probe_{backend}_typed_5." not in line:
            continue
        flags[str(source)] = line.split(" -o ")[0].replace(str(Path.cwd()), "<src>")
    report(tree / "environment.json", dict(backend=backend, cpu=cpu, system=platform.platform(),
           compiler=subprocess.check_output(["c++", "--version"], text=True).splitlines()[0], flags=flags))
    if action == "benchmark-renderer":
        command("cmake", "--build", tree, "--parallel", "3", "--target", f"refql_{backend}_mapping")
        # As in benchmark-compile, invalidate only the client, keeping refql prebuilt.
        target = f"bench_{backend}_renderer"
        directory = tree / "benchmarks"
        objects = directory / "CMakeFiles"
        fixture = objects / (target + "_fixture.dir") / "renderer/main.cpp.o"
        fixture.unlink(missing_ok=True)
        (objects / (target + ".dir") / "renderer/allocations.cpp.o").unlink(missing_ok=True)
        build = ["cmake", "--build", tree, "--parallel", "1", "--target", target]
        clean = measured(tree, *build)
        fixture.unlink()
        incremental = measured(tree, *build)
        report(tree / "compilation.json", dict(clean=clean, incremental=incremental,
               object_bytes=fixture.stat().st_size, executable_bytes=(directory / target).stat().st_size))
        command(sys.executable, "benchmarks/renderer/run.py", tree, backend)
    elif action == "benchmark-compile":
        compilation(tree, backend)
    elif action in ("benchmark-lookup", "benchmark-change"):
        postgres_key_groups(tree, action.removeprefix("benchmark-"))
    elif action in ("benchmark-analytics", "benchmark-analytics-compare", "benchmark-pool", "benchmark-async",
                    "benchmark-expressions", "benchmark-oneshot", "benchmark-ast", "benchmark-upsert", "benchmark-defaults", "benchmark-relationships"):
        workload = action.removeprefix("benchmark-").replace("-", "_")
        cases = ("async", "async_stream") if workload == "async" else (workload,)
        for case in cases:
            target = f"bench_{backend}_{case}"
            command("cmake", "--build", tree, "--parallel", "3", "--target", target)
            duration, repeats = ("0.25s", 9) if workload == "pool" else ("0.1s", 7)
            command(tree / "benchmarks" / target, f"--benchmark_min_time={duration}", f"--benchmark_repetitions={repeats}",
                    "--benchmark_enable_random_interleaving=true", "--benchmark_out_format=json",
                    f"--benchmark_out={tree / (case + '.json')}")
            if workload == "defaults":
                command("cmake", "--build", tree, "--parallel", "3", "--target", target + "_memory")
                command(tree / "benchmarks" / (target + "_memory"), "--allocations",
                        "--benchmark_out_format=json", f"--benchmark_out={tree / 'defaults_memory.json'}")
    elif action in ("benchmark-temporal", "benchmark-decimal", "benchmark-json"):
        name = action.removeprefix("benchmark-")
        target = f"bench_{backend}_{name}"
        command("cmake", "--build", tree, "--parallel", "3", "--target", target)
        command(tree / "benchmarks" / target, tree / f"{name}.csv")
    elif action == "benchmark-constraints":
        target = f"bench_{backend}_constraints"
        command("cmake", "--build", tree, "--parallel", "3", "--target", target)
        command(tree / "benchmarks" / target, tree / "constraints.csv", tree / "plans.txt")
    elif action == "benchmark-pmr":
        target = f"bench_{backend}_pmr"
        command("cmake", "--build", tree, "--parallel", "3", "--target", target)
        command(tree / "benchmarks" / target, tree / "pmr.csv")
        pmr_report(tree)
    elif action == "benchmark-stream":
        postgres_streams(tree)
    else:
        runtime(tree, backend)
