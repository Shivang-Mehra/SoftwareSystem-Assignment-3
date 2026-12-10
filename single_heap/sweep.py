#!/usr/bin/env python3
"""Automate every Task 4 experiment: Cases 1-3, then parameter sweeps for Case 4.

    python3 sweep.py                  # everything, 5 runs per setting
    python3 sweep.py --runs 3         # faster
    python3 sweep.py --skip-sweeps    # only cases 1-3
    python3 sweep.py --skip-cases     # only the sweeps
    python3 sweep.py --fix-size-macro # parenthesise MAX_REQ_SIZE in every build

Writes:
    sweep_results.csv   one row per run (all metrics + the parameter values used)
    sweep_summary.csv   one row per setting (means, how many runs failed) - use for the README
Edit the CONFIG block below to match your code and to change the sweeps.
"""
import argparse, csv, os, re, statistics, subprocess, sys, tempfile, time

# ================================ CONFIG =====================================
FIT_MACRO = "USE_BEST_FIT"     # 1 = best-fit, 0 = first-fit
MERGE_MACRO = "USE_MERGE"      # 1 = merge on, 0 = merge off
SOURCES = ["allocator.c", "freelist.c"]
STRESS_SRC = "allocation_stress_test.c"

# (case, fit label, fit value, merge label, merge value)
CASES = [
    (1, "first-fit", 0, "off", 0),
    (2, "best-fit",  1, "off", 0),
    (3, "first-fit", 0, "on",  1),
    (3, "best-fit",  1, "on",  1),
]

# Case 4 sweeps. Each sweep changes ONE #define in the stress test, all others stay default.
SWEEP_FIT = ("best-fit", 1, "on", 1)          # configuration used for the sweeps
SWEEPS = {
    "LIVE":         [512, 576, 640, 704, 768, 896],
    "MAX_REQ_SIZE": [32 * 1024, 40 * 1024, 48 * 1024, 56 * 1024, 64 * 1024],
    "D_FREQ":       [128, 256, 512, 1024, 4096],
}
# =============================================================================

NUM = r"([0-9]+(?:\.[0-9]+)?)"
METRICS = [
    "mem_size_MB", "total_requests", "memory_requested_MB", "memory_allocated_MB",
    "successful_allocations", "successful_requests_pct", "successful_bytes_pct",
    "requests_before_first_failure", "mem_allocated_before_failure_MB",
    "free_mem_at_failure_KB", "request_size_at_failure_KB",
    "utilization_at_failure", "BTF_x_MEM_SIZE", "freelist_final", "freelist_max",
    "extfrag_final", "extfrag_max",
]
COLUMNS = ["case", "fit", "merge", "param", "value", "run"] + METRICS + ["failed", "notes"]


def grab(pattern, text):
    m = re.search(pattern, text)
    return m.group(1) if m else ""


def section(text, start, end=None):
    i = text.find(start)
    if i < 0:
        return ""
    j = text.find(end, i + len(start)) if end else -1
    return text[i:j] if j >= 0 else text[i:]


def parse_report(out):
    overall = section(out, "Overall:", "Success Ratios:")
    ratios = section(out, "Success Ratios:", "Before Heap Overflow")
    fail = section(out, "Before Heap Overflow", "Freelist Length:")
    flen = section(out, "Freelist Length:", "External Fragmentation")
    frag = section(out, "External Fragmentation")
    return {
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
        "_failed": "(No failure occurred)" not in fail and "Before Heap Overflow" in out,
    }


def patch_source(src_text, overrides, fix_size_macro):
    """Return the stress-test source with chosen #define values replaced."""
    text = src_text
    for name, value in overrides.items():
        pat = re.compile(r"^(\s*#define\s+" + name + r"\b)[ \t]+[^/\n]*", re.M)
        if not pat.search(text):
            sys.exit(f"Could not find '#define {name}' in {STRESS_SRC}")
        text = pat.sub(lambda m: f"{m.group(1)} {value}", text, count=1)
    if fix_size_macro:
        # wrap MAX_REQ_SIZE's value in parentheses so '%' binds correctly
        pat = re.compile(r"^(\s*#define\s+MAX_REQ_SIZE\b)[ \t]+([^/\n]*?)[ \t]*(//.*)?$", re.M)
        def wrap(m):
            val = m.group(2).strip()
            if not val.startswith("("):
                val = f"({val})"
            return f"{m.group(1)} {val} {m.group(3) or ''}".rstrip()
        text = pat.sub(wrap, text, count=1)
    return text


def build(binary, stress_path, fit_val, merge_val):
    cmd = ["gcc", "-Wall", "-Wextra", "-Wno-unused-function", "-O1", "-g", "-I", ".",
           f"-D{FIT_MACRO}={fit_val}", f"-D{MERGE_MACRO}={merge_val}",
           "-o", binary, *SOURCES, stress_path]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("Build failed:\n" + r.stderr)
    return r.stderr.strip()


def run_setting(ctx, case, fit, fit_val, merge, merge_val, param, value, overrides):
    label = f"case {case} | {fit}, merge {merge}" + (f" | {param}={value}" if param else "")
    src = patch_source(ctx["stress_text"], overrides, ctx["fix_size_macro"])
    stress_path = os.path.join(ctx["tmp"], "stress_variant.c")
    with open(stress_path, "w") as f:
        f.write(src)
    binary = os.path.join(ctx["tmp"], "stress_bin")
    warn = build(binary, stress_path, fit_val, merge_val)
    if warn and not ctx["warned"]:
        print("  compiler warnings (shown once):\n" + warn)
        ctx["warned"] = True
    rows = []
    for run in range(1, ctx["runs"] + 1):
        r = subprocess.run([binary], capture_output=True, text=True, timeout=900)
        if r.returncode != 0:
            print(f"  {label} run {run}: exit code {r.returncode}")
        row = parse_report(r.stdout)
        failed = row.pop("_failed")
        row.update(case=case, fit=fit, merge=merge, param=param or "", value=value if param else "",
                   run=run, failed=int(failed),
                   notes=("no failure" if not failed else "") + ("; size macro fixed" if ctx["fix_size_macro"] else ""))
        ctx["writer"].writerow(row)
        rows.append(row)
        time.sleep(1.1)   # the test seeds rand() with time(0): same-second runs would be identical
    summarise(ctx, label, case, fit, merge, param, value, rows)


def mean(rows, key):
    vals = [float(r[key]) for r in rows if r.get(key) not in ("", None)]
    return round(statistics.mean(vals), 4) if vals else ""


def summarise(ctx, label, case, fit, merge, param, value, rows):
    s = {
        "case": case, "fit": fit, "merge": merge, "param": param or "", "value": value if param else "",
        "runs": len(rows), "runs_with_failure": sum(r["failed"] for r in rows),
        "mean_successful_allocations": mean(rows, "successful_allocations"),
        "mean_success_requests_pct": mean(rows, "successful_requests_pct"),
        "mean_BTF": mean(rows, "BTF_x_MEM_SIZE"),
        "mean_utilization_at_failure": mean(rows, "utilization_at_failure"),
        "mean_freelist_final": mean(rows, "freelist_final"),
        "mean_freelist_max": mean(rows, "freelist_max"),
        "mean_extfrag_final": mean(rows, "extfrag_final"),
        "mean_extfrag_max": mean(rows, "extfrag_max"),
    }
    ctx["summary"].append(s)
    print(f"  {label}: failures {s['runs_with_failure']}/{s['runs']}, "
          f"success {s['mean_success_requests_pct']}%, list_final {s['mean_freelist_final']}, "
          f"frag_final {s['mean_extfrag_final']}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--skip-cases", action="store_true")
    ap.add_argument("--skip-sweeps", action="store_true")
    ap.add_argument("--only-sweeps", nargs="*", help="sweep names to run, e.g. LIVE MAX_REQ_SIZE")
    ap.add_argument("--fix-size-macro", action="store_true",
                    help="wrap MAX_REQ_SIZE in parentheses in every build (fixes the % precedence bug)")
    ap.add_argument("--out", default="sweep_results.csv")
    ap.add_argument("--summary", default="sweep_summary.csv")
    args = ap.parse_args()

    for p in SOURCES + [STRESS_SRC]:
        if not os.path.exists(p):
            sys.exit(f"Missing {p}: run this from your project folder.")
    with open(STRESS_SRC) as f:
        stress_text = f.read()

    with tempfile.TemporaryDirectory() as tmp, open(args.out, "w", newline="") as fout:
        writer = csv.DictWriter(fout, fieldnames=COLUMNS)
        writer.writeheader()
        ctx = dict(tmp=tmp, writer=writer, runs=args.runs, stress_text=stress_text,
                   fix_size_macro=args.fix_size_macro, summary=[], warned=False)

        if not args.skip_cases:
            print("== Cases 1-3 (default stress parameters) ==")
            for case, fit, fv, merge, mv in CASES:
                run_setting(ctx, case, fit, fv, merge, mv, None, None, {})

        if not args.skip_sweeps:
            fit, fv, merge, mv = SWEEP_FIT
            for name, values in SWEEPS.items():
                if args.only_sweeps and name not in args.only_sweeps:
                    continue
                print(f"== Case 4 sweep: {name} ({fit}, merge {merge}) ==")
                for v in values:
                    run_setting(ctx, 4, fit, fv, merge, mv, name, v, {name: v})
                fout.flush()

    cols = list(ctx["summary"][0].keys()) if ctx["summary"] else []
    with open(args.summary, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols)
        w.writeheader()
        w.writerows(ctx["summary"])

    # report the breaking point of each sweep
    for name in SWEEPS:
        broke = [s for s in ctx["summary"] if s["param"] == name and s["runs_with_failure"] > 0]
        if broke:
            print(f"{name}: first failures appear at {broke[0]['value']} "
                  f"({broke[0]['runs_with_failure']}/{broke[0]['runs']} runs)")
        elif any(s["param"] == name for s in ctx["summary"]):
            print(f"{name}: no failures in the tested range - extend the list in SWEEPS")
    print(f"Done. Per-run rows: {args.out}   Per-setting summary: {args.summary}")


if __name__ == "__main__":
    main()