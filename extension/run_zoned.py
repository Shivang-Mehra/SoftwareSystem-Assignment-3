#!/usr/bin/env python3
"""Run the zoned (size-class arena) allocator through the stress test, several times.

Run from the folder holding the ZONED allocator.c, allocator.h, freelist.c, freelist.h
and allocation_stress_test_zones.c:

    python3 run_zoned.py                       # 5 runs
    python3 run_zoned.py --runs 10
    python3 run_zoned.py --stress allocation_stress_test.c      # if your file has another name
    python3 run_zoned.py --compare single_heap/sweep_results.csv

Writes zoned_results.csv (one row per run) and prints a summary table.
Uses the parenthesised MAX_REQ_SIZE, like the single-heap runs (use --original-macro to keep the provided one).
"""
import argparse, csv, os, re, statistics as st, subprocess, sys, tempfile, time

SOURCES = ["allocator.c", "freelist.c", "slab.c"]
STRESS_SRC = "allocation_stress_test_zones.c"
NUM = r"([0-9]+(?:\.[0-9]+)?)"

COLUMNS = [
    "run", "mem_size_MB", "total_requests", "memory_requested_MB", "memory_allocated_MB",
    "successful_allocations", "successful_requests_pct", "successful_bytes_pct",
    "requests_before_first_failure", "mem_allocated_before_failure_MB", "free_mem_at_failure_KB",
    "request_size_at_failure_KB", "utilization_at_failure", "BTF_x_MEM_SIZE",
    "freelist_final", "freelist_max", "extfrag_final", "extfrag_max",
    "tiny_frag_final", "tiny_frag_max", "small_frag_final", "small_frag_max",
    "medium_frag_final", "medium_frag_max",
    "fail_tiny_free_KB", "fail_small_free_KB", "fail_medium_free_KB", "fail_medium_largest_KB", "failed",
]


def grab(pat, text):
    m = re.search(pat, text)
    return m.group(1) if m else ""


def section(text, start, end=None):
    i = text.find(start)
    if i < 0:
        return ""
    j = text.find(end, i + len(start)) if end else -1
    return text[i:j] if j >= 0 else text[i:]


def parse(out):
    overall = section(out, "Overall:", "Success Ratios:")
    ratios = section(out, "Success Ratios:", "Before Heap Overflow")
    fail = section(out, "Before Heap Overflow", "Freelist Length:")
    flen = section(out, "Freelist Length:", "External Fragmentation (1 - L/F):")
    frag = section(out, "External Fragmentation (1 - L/F):", "External Fragmentation per Zone")
    zone = section(out, "External Fragmentation per Zone")
    row = {
        "mem_size_MB": grab(r"Total Memory:\s*" + NUM, overall),
        "total_requests": grab(r"Requests:\s*([0-9]+)", overall),
        "memory_requested_MB": grab(r"Memory Requested:\s*" + NUM, overall),
        "memory_allocated_MB": grab(r"Memory Allocated:\s*" + NUM, overall),
        "successful_allocations": grab(r"Successful Allocations:\s*([0-9]+)", ratios),
        "successful_requests_pct": grab(r"Successful Requests:\s*" + NUM, ratios),
        "successful_bytes_pct": grab(r"Successful Allocation \(bytes\):\s*" + NUM, ratios),
        "requests_before_first_failure": grab(r"Requests:\s*([0-9]+)", fail),
        "mem_allocated_before_failure_MB": grab(r"Memory Allocated:\s*" + NUM, fail),
        "free_mem_at_failure_KB": grab(r"Free Memory at Failure:.*\(" + NUM + r" KB\)", fail),
        "request_size_at_failure_KB": grab(r"Request Size at Failure:\s*" + NUM, fail),
        "utilization_at_failure": grab(r"Memory Utilization at Failure:\s*" + NUM, fail),
        "BTF_x_MEM_SIZE": grab(r"\(BTF\):\s*" + NUM, fail),
        "freelist_final": grab(r"Final:\s*([0-9]+)", flen),
        "freelist_max": grab(r"Maximum:\s*([0-9]+)", flen),
        "extfrag_final": grab(r"Final:\s*" + NUM, frag),
        "extfrag_max": grab(r"Maximum:\s*" + NUM, frag),
        "failed": int("(No failure occurred)" not in fail and "Before Heap Overflow" in out),
    }
    for name in ("TINY", "SMALL", "MEDIUM"):
        m = re.search(name + r"\s+Final:\s*" + NUM + r"\s+Maximum:\s*" + NUM, zone)
        row[name.lower() + "_frag_final"] = m.group(1) if m else ""
        row[name.lower() + "_frag_max"] = m.group(2) if m else ""
    # per-zone free memory at the first failure (only present when a failure occurred)
    for name in ("TINY", "SMALL", "MEDIUM"):
        m = re.search(name + r"\s+Free:\s*" + NUM + r"\s+Largest:\s*" + NUM, fail)
        row["fail_" + name.lower() + "_free_KB"] = m.group(1) if m else ""
        if name == "MEDIUM":
            row["fail_medium_largest_KB"] = m.group(2) if m else ""
    return row


def fix_macro(text):
    pat = re.compile(r"^(\s*#define\s+MAX_REQ_SIZE\b)[ \t]+([^/\n]*?)[ \t]*(//.*)?$", re.M)
    def wrap(m):
        val = m.group(2).strip()
        if not val.startswith("("):
            val = f"({val})"
        return f"{m.group(1)} {val} {m.group(3) or ''}".rstrip()
    return pat.sub(wrap, text, count=1)


def num(rows, key):
    v = [float(r[key]) for r in rows if r.get(key) not in ("", None)]
    return v


def fmt(v):
    if not v:
        return "n/a"
    lo, hi, mean = min(v), max(v), st.mean(v)
    return f"{mean:,.4g}  ({lo:,.4g} to {hi:,.4g})" if len(v) > 1 else f"{mean:,.4g}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--out", default="zoned_results.csv")
    ap.add_argument("--compare", help="single-heap sweep_results.csv to compare against (Case 3 best-fit rows)")
    ap.add_argument("--stress", default=STRESS_SRC, help="stress test source file (default: %(default)s)")
    ap.add_argument("--cflags", default="", help='extra compiler flags, e.g. "-DUSE_SLAB=1 -DALLOC_DEBUG=1"')
    ap.add_argument("--original-macro", action="store_true", help="keep the provided MAX_REQ_SIZE definition")
    args = ap.parse_args()

    for f in SOURCES + [args.stress]:
        if not os.path.exists(f):
            sys.exit(f"Missing {f}: run this from the folder with the zoned files.")
    text = open(args.stress).read()
    if not args.original_macro:
        text = fix_macro(text)

    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "zoned_stress.c")
        open(src, "w").write(text)
        binary = os.path.join(tmp, "zoned_stress")
        r = subprocess.run(["gcc", "-Wall", "-Wextra", "-O1", "-g", "-I", ".", *args.cflags.split(), "-o", binary, *SOURCES, src],
                           capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit("Build failed:\n" + r.stderr)
        if r.stderr.strip():
            print("compiler warnings:\n" + r.stderr)
        for i in range(1, args.runs + 1):
            out = subprocess.run([binary], capture_output=True, text=True, timeout=900).stdout
            row = parse(out)
            row["run"] = i
            rows.append(row)
            print(f"run {i}: success {row['successful_requests_pct']}%  BTF {row['BTF_x_MEM_SIZE'] or 'n/a'}  "
                  f"frag tiny/small/medium {row['tiny_frag_final']}/{row['small_frag_final']}/{row['medium_frag_final']}")
            time.sleep(1.1)   # the test seeds rand() with time(0)

    with open(args.out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLUMNS)
        w.writeheader()
        w.writerows(rows)

    print(f"\nZoned allocator, best-fit + merge, {args.runs} runs: mean (min to max)")
    for k in COLUMNS[1:-1]:
        print(f"  {k:34s} {fmt(num(rows, k))}")

    if args.compare:
        with open(args.compare) as f:
            single = [r for r in csv.DictReader(f)
                      if r["case"] == "3" and r["fit"] == "best-fit" and r["merge"] == "on" and not r["param"]]
        if not single:
            print("\n(no Case 3 best-fit rows found in the comparison file)")
        else:
            print(f"\nComparison with single heap (Case 3, best-fit + merge, {len(single)} runs), mean (min to max)")
            print(f"  {'metric':34s} {'zoned':34s} single heap")
            for k in ["successful_allocations", "successful_requests_pct", "successful_bytes_pct",
                      "BTF_x_MEM_SIZE", "freelist_final", "freelist_max", "extfrag_final", "extfrag_max"]:
                print(f"  {k:34s} {fmt(num(rows, k)):34s} {fmt(num(single, k))}")
    print(f"\nPer-run rows written to {args.out}")


if __name__ == "__main__":
    main()