"""Verify paired full-matrix sample counts and report time and useful throughput."""
import csv
import json
import math
import statistics
import struct

summary = {}
for b in (5, 8):
    with open(f"bsr{b}.bin", "rb") as stream:
        n, nz, width = struct.unpack("<3Q", stream.read(24))
    assert width == b
    with open(f"{b}.csv") as stream:
        rows = list(csv.DictReader(stream))
    assert [int(row["iteration"]) for row in rows] == list(range(1, 10001))
    stats = {"rows": n, "nonzero_blocks": nz, "samples_per_backend": len(rows)}
    backends = [c[:-3] for c in rows[0].keys() if c.endswith("_ns")]
    for backend in backends:
        times = sorted(int(row[backend+"_ns"]) for row in rows)
        assert times[0] > 0
        mid = statistics.median(times)
        stats[backend] = {
            "median_us": mid/1000, "mean_us": statistics.mean(times)/1000,
            "p95_us": times[math.ceil(len(times)*0.95)-1]/1000,
            "median_gflops": (2*nz*b*b)/mid,
        }
    stats["sme_time_over_sve_time"] = stats["sme"]["median_us"] / stats["sve"]["median_us"]
    if "sme_col" in stats:
        stats["sme_col_time_over_sve_time"] = stats["sme_col"]["median_us"] / stats["sve"]["median_us"]
        stats["sme_col_time_over_sme_time"] = stats["sme_col"]["median_us"] / stats["sme"]["median_us"]
    if "sme_col_pp8" in stats:
        stats["sme_col_pp8_time_over_sve_time"] = stats["sme_col_pp8"]["median_us"] / stats["sve"]["median_us"]
        stats["sme_col_pp8_time_over_sme_col_time"] = stats["sme_col_pp8"]["median_us"] / stats["sme_col"]["median_us"]
    if "ssve" in stats:
        stats["ssve_time_over_sve_time"] = stats["ssve"]["median_us"] / stats["sve"]["median_us"]
    summary[b] = stats
print(json.dumps(summary, indent=2, allow_nan=False))
