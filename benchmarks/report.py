"""Render one backend's completed runs as a portable Markdown report."""
import json
import re
import sys
from pathlib import Path


def load(path):
    if not path.is_file():
        raise SystemExit(f"Missing {path.name}. Run benchmark and benchmark-compile for this backend first.")
    return json.loads(path.read_text())


def table(columns, rows):
    def line(values):
        return "| " + " | ".join(map(str, values)) + " |"
    return "\n".join([line(columns), line(["---"] * len(columns)), *(line(row) for row in rows)])


def summarize(tree, runtime_only=False):
    run = tree / "benchmark"
    build = tree / "benchmark-compile"
    env = load(run / "environment.json")
    if not runtime_only:
        compiler = load(build / "environment.json")
        for field in ("backend", "compiler", "cpu", "system"):
            if env[field] != compiler[field]:
                raise SystemExit(f"Different {field} across runs. Re-run both commands in one environment.")
    backend = env["backend"]
    title = "SQLite" if backend == "sqlite" else "PostgreSQL"
    pages = [f"# {title} measurements", f'{env["compiler"]} on {env["cpu"]}, {env["system"]}.',
             "See [methodology and limitations](../BENCHMARKS.md) for what each operation includes."]
    for storage in (["memory", "file"] if backend == "sqlite" else ["server"]):
        prefix = run / f"{backend}-{storage}"
        data = load(prefix.with_suffix(".json"))
        ctx = data["context"]
        if ctx["storage"] != storage or ctx["library_build_type"] != "release":
            raise SystemExit("Expected the matching storage mode and a Release benchmark framework.")
        details = (f'SQLite {ctx["sqlite"]}, journal mode {ctx["journal_mode"]}, synchronous {ctx["synchronous"]}'
                   if backend == "sqlite" else f'Server {ctx["server"]}, libpq {ctx["libpq"]}')
        pages.extend([f"## {storage.capitalize()}",
                      f'{details}. Google Benchmark {ctx["library_version"]}, {ctx["date"]}.'])
        rss = load(prefix.with_name(prefix.name + "-memory.json"))
        pages.append(table(["Separate client process", "Peak KiB"],
                           [(key, value["peak_kib"]) for key, value in rss.items()]))
        samples = {}
        for result in data["benchmarks"]:
            if result.get("error_occurred"):
                raise SystemExit(f'Failed benchmark {result["name"]}')
            if result["run_type"] != "aggregate":
                continue
            if result["repetitions"] != 3:
                raise SystemExit("Expected three repetitions per workload")
            if result["time_unit"] != "ns":
                raise SystemExit("Unexpected time unit")
            name = re.sub(r"(/iterations:\d+)?/real_time$", "", result["run_name"])
            samples.setdefault(name, {})[result["aggregate_name"]] = result["real_time"]
        if not samples or any(not {"median", "cv"} <= row.keys() for row in samples.values()):
            raise SystemExit("Incomplete timing results")
        pages.append("Wall time per operation or complete batch. CV is the coefficient of variation across three runs.")
        pages.append(table(["Workload", "Median µs", "CV"],
                           [(key, format(v['median'] / 1000, ',.5f').rstrip('0').rstrip('.'), f'{v["cv"]:.1%}') for key, v in samples.items()]))
    if runtime_only:
        return "\n\n".join(pages) + "\n"
    pages.extend(["## Consumer compilation",
                  "Each time includes linking. Peak memory is the clean build's maximum RSS. Sizes are bytes."])
    pages.append(table(["Case", "Fields", "Clean s", "Rebuild s", "Peak KiB", "Object B", "Executable B"],
                       [(r["case"], r["fields"], r["clean"]["seconds"], r["incremental"]["seconds"],
                         r["clean"]["peak_kib"], r["object_bytes"], r["executable_bytes"])
                        for r in load(build / "compilation.json")]))
    return "\n\n".join(pages) + "\n"


if __name__ == "__main__":
    tree = Path(sys.argv[1])
    runtime_only = sys.argv[2:] == ["--runtime-only"]
    output = tree / ("runtime.md" if runtime_only else "report.md")
    output.write_text(summarize(tree, runtime_only))
    print(output)
