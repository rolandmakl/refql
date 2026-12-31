"""Measure the two SELECT builders. Only verification and the db phase use a database."""
import csv
import json
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile


def command(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def rows(path):
    with path.open() as stream:
        return list(csv.reader(stream, delimiter="\t"))


def profile(exe, tree):
    # Simulate the same cache hierarchy on every machine. Collection is
    # toggled inside each loop, with prebuilt inputs and warmup excluded.
    counters = {}
    with tempfile.TemporaryDirectory(dir=tree) as scratch:
        directory = Path(scratch)
        command("valgrind", "--tool=callgrind", "--cache-sim=yes", "--branch-sim=yes",
                "--collect-atstart=no", "--I1=32768,8,64", "--D1=32768,8,64",
                "--LL=8388608,16,64", "--error-exitcode=9",
                f"--callgrind-out-file={directory}/counts", exe, "cache", tree / "loops.tsv")
        loops = dict(rows(tree / "loops.tsv"))
        for path in directory.glob("counts.*"):
            fields = path.read_text().splitlines()
            name = next(line.rsplit(" ", 1)[-1] for line in fields if line.startswith("desc: Trigger:"))
            events = next(line.split()[1:] for line in fields if line.startswith("events:"))
            totals = next(line.split()[1:] for line in fields if line.startswith("totals:"))
            counts = dict.fromkeys(events, 0)
            counts.update(zip(events, map(int, totals)))
            if name in counters or not counts["Ir"]:
                raise RuntimeError(f"invalid profile for {name}")
            counters[name] = {key: value / int(loops[name]) for key, value in counts.items()}
    if counters.keys() != loops.keys():
        raise RuntimeError("incomplete Callgrind output")
    return counters


def timing(tree):
    samples = {}
    for source in ("time", "db"):
        for name, repeat, iterations, cpu, elapsed in rows(tree / (source + ".tsv")):
            samples.setdefault(name, []).append((float(cpu), float(elapsed)))
    results = {}
    for name, runs in samples.items():
        if len(runs) != 7:
            raise RuntimeError(f"incomplete samples for {name}")
        results[name] = {}
        for label, series in zip(("cpu_ns", "wall_ns"), zip(*runs)):
            lower, middle, upper = statistics.quantiles(series, method="inclusive")
            results[name][label] = middle
            results[name][label + "_iqr"] = upper - lower
    return results


def main(tree, backend):
    target = f"bench_{backend}_renderer"
    exe = tree / "benchmarks" / target
    command("cmake", "--build", tree, "--parallel", "3", "--target", target, target + "_memory")
    with (tree / "types.txt").open("w") as stream:
        command(exe, "layout", tree / "layout.tsv", stdout=stream)
        command("size", "-A", exe, stdout=stream)
    command(exe, "time", tree / "time.tsv")
    command(exe, "db", tree / "db.tsv")
    with (tree / "working-set.tsv").open("w") as stream:
        command(str(exe) + "_memory", "memory", tree / "memory.tsv", stdout=stream)
    summarize(tree, profile(exe, tree))


def miss_rates(events):
    def percent(misses, references):
        return round(100 * misses / references, 6) if references else None

    data = events["D1mr"] + events["D1mw"]
    last = events["ILmr"] + events["DLmr"] + events["DLmw"]
    return {
        "I1_miss_pct": percent(events["I1mr"], events["Ir"]),
        "D1_miss_pct": percent(data, events["Dr"] + events["Dw"]),
        "LL_local_miss_pct": percent(last, events["I1mr"] + data),
        "branch_miss_pct": percent(events["Bcm"] + events["Bim"], events["Bc"] + events["Bi"]),
    }


def summarize(tree, cache):
    results = timing(tree)
    if cache.keys() != {row[0] for row in rows(tree / "time.tsv")}:
        raise RuntimeError("profiling and timing workloads differ")
    for name, events in cache.items():
        results[name]["simulated"] = events
        results[name]["rates"] = miss_rates(events)
    for name, resident in rows(tree / "working-set.tsv"):
        results[name]["resident_B"] = int(resident)
    for name, *values in rows(tree / "memory.tsv"):
        results[name]["allocations"] = dict(zip(("calls", "bytes", "live", "peak"), map(int, values)))
    (tree / "renderer.json").write_text(json.dumps(results, indent=2, sort_keys=True) + "\n")
    with (tree / "renderer.csv").open("w", newline="") as stream:
        events = "Ir Dr Dw I1mr D1mr D1mw ILmr DLmr DLmw Bc Bcm Bi Bim".split()
        rates = next(iter(results.values()))["rates"].keys()
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["workload", "cpu_ns", "cpu_ns_iqr", "wall_ns", "wall_ns_iqr",
                         "new_calls", "requested_B", "live_B", "peak_B", "resident_B", *events, *rates])
        for name, result in results.items():
            times = [round(result[key], 3) for key in ("cpu_ns", "cpu_ns_iqr", "wall_ns", "wall_ns_iqr")]
            memory = result.get("allocations", {})
            counters = result.get("simulated", {})
            writer.writerow([name, *times, *(memory.get(k) for k in ("calls", "bytes", "live", "peak")),
                             result.get("resident_B"), *(round(counters[k], 6) if counters else None for k in events),
                             *(result.get("rates", {}).get(k) for k in rates)])
    print("Workload                         CPU ns    Wall ns    new calls    Peak B    D1 misses")
    for name, data in results.items():
        mem = data.get("allocations", {})
        counters = data.get("simulated", {})
        d1 = f"{counters['D1mr'] + counters['D1mw']:.2f}" if counters else "-"
        print(f"{name:31} {data['cpu_ns']:7.1f} {data['wall_ns']:10.1f} "
              f"{mem.get('calls', '-'):12} {mem.get('peak', '-'):9} {d1:12}")
    print(tree / "renderer.json")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
