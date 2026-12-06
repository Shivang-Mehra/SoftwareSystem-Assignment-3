#!/usr/bin/env python3

import argparse, csv, os, re, subprocess, sys, time

FIT_MACRO   = "USE_BEST_FIT"   # value 1 = best-fit, 0 = first-fit
MERGE_MACRO = "USE_MERGE"      # value 1 = merge on, 0 = merge off

SOURCES = ["allocator.c", "freelist.c"]
STRESS_SRC = "allocation_stress_test.c"
OUT_CSV = "stress_results_auto.csv"

# (case, fit label, fit value, merge label, merge value)
CASES = [
    (1, "first-fit", 0, "off", 0),
    (2, "best-fit",  1, "off", 0),
    (3, "first-fit", 0, "on",  1),
    (3, "best-fit",  1, "on",  1),
]

COLUMNS = [
    "case", "fit", "merge", "run", "mem_size_MB", "successful_requests_pct",
    "successful_bytes_pct", "requests_before_first_failure",
    "mem_allocated_before_failure_MB", "free_mem_at_failure_KB",
    "request_size_at_failure_KB", "utilization_at_failure", "BTF_x_MEM_SIZE",
    "freelist_final", "freelist_max", "extfrag_final", "extfrag_max", "notes",
]

NUM = r"([0-9]+(?:\.[0-9]+)?)"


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
        # if no failure occurred, the failure-only fields stay blank
        "_no_failure": "(No failure occurred)" in fail,
    }


def build(binary, stress_src, fit_val, merge_val):
    cmd = ["gcc", "-Wall", "-Wextra", "-g",
           f"-D{FIT_MACRO}={fit_val}", f"-D{MERGE_MACRO}={merge_val}",
           "-o", binary, *SOURCES, stress_src]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("Build failed:\n" + r.stderr)
    if r.stderr.strip():
        print("  compiler warnings:\n" + r.stderr)


def run_config(case, fit, fit_val, merge, merge_val, runs, stress_src, note, writer):
    binary = f"stress_c{case}_{fit.split('-')[0]}_{merge}"
    print(f"Case {case}: {fit}, merge {merge}  ->  building {binary}")
    build(binary, stress_src, fit_val, merge_val)
    for run in range(1, runs + 1):
        r = subprocess.run(["./" + binary], capture_output=True, text=True, timeout=600)
        if r.returncode != 0:
            print(f"  run {run}: exited with code {r.returncode}")
        row = parse_report(r.stdout)
        no_fail = row.pop("_no_failure")
        row.update(case=case, fit=fit, merge=merge, run=run,
                   notes=("no failure; " if no_fail else "") + note)
        writer.writerow(row)
        print(f"  run {run}: success {row['successful_requests_pct']}%  "
              f"frag_final {row['extfrag_final']}  list_final {row['freelist_final']}")
        # the test seeds the RNG with time(0): runs in the same second would be identical
        time.sleep(1.1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--only", type=int, nargs="*", help="case numbers to run (default 1 2 3)")
    ap.add_argument("--case4-src", help="modified copy of the stress test for case 4")
    ap.add_argument("--case4-note", default="", help="describe the parameters you changed")
    ap.add_argument("--out", default=OUT_CSV)
    ap.add_argument("--append", action="store_true",
                    help="keep previous results and add to them (default: start fresh)")
    args = ap.parse_args()

    wanted = set(args.only) if args.only else {1, 2, 3}
    # default: overwrite old results; use --append to keep them (e.g. for case 4 afterwards)
    mode = "a" if args.append else "w"
    new_file = mode == "w" or not os.path.exists(args.out) or os.path.getsize(args.out) == 0
    with open(args.out, mode, newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLUMNS)
        if new_file:
            w.writeheader()
        for case, fit, fv, merge, mv in CASES:
            if case in wanted:
                run_config(case, fit, fv, merge, mv, args.runs, STRESS_SRC, "", w)
        if args.case4_src:
            run_config(4, "best-fit", 1, "on", 1, args.runs, args.case4_src,
                       args.case4_note, w)
    print(f"Done. Results written to {args.out}")


if __name__ == "__main__":
    main()