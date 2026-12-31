"""Verify matching renderer runs and export measurements and optional layouts."""
import argparse
import csv
import json
from pathlib import Path
import statistics
import sys


def indexed(rows, key):
    result = {}
    for row in rows:
        name = row[key]
        if name in result:
            raise ValueError(f"duplicate workload {name}")
        result[name] = row
    if not result:
        raise ValueError("empty benchmark")
    return result


def read_run(tree):
    env = json.loads((tree / "environment.json").read_text())
    version = (tree / "types.txt").read_text().splitlines()[0]
    with (tree / "layout.tsv").open() as stream:
        shapes = indexed(csv.reader(stream, delimiter="\t"), 0)
    with (tree / "renderer.csv").open() as stream:
        results = indexed(csv.DictReader(stream), "workload")
    return env, version, shapes, results


def recheck(tree, results):
    samples = {}
    with (tree / "repeat.tsv").open() as stream:
        for name, repeat, iterations, cpu, elapsed in csv.reader(stream, delimiter="\t"):
            samples.setdefault(name, []).append(float(cpu))
    if samples.keys() != {name for name, row in results.items() if row["Ir"]}:
        raise ValueError(f"offline workload mismatch in {tree}")
    for name, values in samples.items():
        if len(values) != 7:
            raise ValueError(f"incomplete repeat for {name}")
        lower, middle, upper = statistics.quantiles(values, method="inclusive")
        results[name].update(repeat_cpu_ns=round(middle, 3), repeat_cpu_ns_iqr=round(upper - lower, 3))


def compare(before, after, output, layout=None, repeat=False):
    old_env, old_version, old_shapes, old = read_run(before)
    new_env, new_version, new_shapes, new = read_run(after)
    if old_env != new_env or old_version != new_version:
        raise ValueError("toolchain, host or database changed")
    if old.keys() != new.keys() or old_shapes.keys() != new_shapes.keys():
        raise ValueError("workloads differ")
    for name, row in old_shapes.items():
        # Slot count, ordered values and SQL must match. Allow changes to
        # storage, SQL buffer capacity and measured timings.
        other = new_shapes[name]
        if row[6] != other[6] or row[9:] != other[9:]:
            raise ValueError(f"SQL or binding mismatch in {name}")
    if repeat:
        recheck(before, old)
        recheck(after, new)
    if layout:
        with layout.open("w", newline="") as stream:
            writer = csv.writer(stream, delimiter="\t", lineterminator="\n")
            writer.writerow(["revision", "shape", "object_B", "predicate_B", "projection_B",
                             "scalar_B", "conditions_B", "slots", "length", "capacity", "bindings", "sql"])
            for name, row in old_shapes.items():
                writer.writerow(["before", *row])
                writer.writerow(["after", *new_shapes[name]])
    fields = list(dict.fromkeys(key for row in old.values() for key in row))
    writer = csv.DictWriter(output, ["revision", *fields], lineterminator="\n")
    writer.writeheader()
    for name, row in old.items():
        writer.writerow(dict(revision="before", **row))
        writer.writerow(dict(revision="after", **new[name]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--layout", type=Path)
    parser.add_argument("--repeat", action="store_true", help="include a second offline run from repeat.tsv")
    args = parser.parse_args()
    compare(args.baseline, args.candidate, sys.stdout, args.layout, args.repeat)
