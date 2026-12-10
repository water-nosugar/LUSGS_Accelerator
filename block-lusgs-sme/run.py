#!/usr/bin/env python3
"""Benchmark native solvers on one fixed dataset and CPU."""
import argparse
import hashlib
import json
import os
import statistics
import subprocess
import time
from pathlib import Path

BIN = Path(__file__).resolve().parent / "bin"
PHASE1 = ("sme-a", "sme-a-prep8", "sme-a-dinv", "sme-a-svetrsv", "sve-a")
PHASE2 = ("sme-a-dinv", "sme-a-dinv-pp8", "sme-a-dinv-stream",
          "sme-a-dinv-align", "sme-a-dinv-pf")
PHASE34 = ("sme-a-dinv", "sme-p3-s3", "sme-p3-s4", "sme-p4-s5")
PHASE5 = ("sme-a-dinv", "sme-p4-s5", "sme-p4-s5-res", "sme-p4-s5-pack", "sme-p5-s6")
PREPARE_ABLATION = ("sme-p5-s6-fixed", "sme-p5-s6-scratch", "sme-p5-s6",
                    "sme-p5-s6-factor", "sme-p5-s6-combined")
PREPARE_COMPARISONS = (
    (PREPARE_ABLATION[1], PREPARE_ABLATION[0]),
    (PREPARE_ABLATION[2], PREPARE_ABLATION[1]),
    (PREPARE_ABLATION[2], PREPARE_ABLATION[0]),
    (PREPARE_ABLATION[3], PREPARE_ABLATION[1]),
    (PREPARE_ABLATION[3], PREPARE_ABLATION[0]),
    (PREPARE_ABLATION[4], PREPARE_ABLATION[3]),
    (PREPARE_ABLATION[4], PREPARE_ABLATION[2]),
    (PREPARE_ABLATION[4], PREPARE_ABLATION[0]),
)
PHASE5_COMPARISONS = (
    ("sme-p4-s5", "sme-a-dinv"),
    ("sme-p4-s5-res", "sme-p4-s5"),
    ("sme-p4-s5-pack", "sme-p4-s5-res"),
    ("sme-p5-s6", "sme-p4-s5-res"),
    *zip(PHASE5[2:], ("sve-a",) * 3),
    ("sme-p5-s6", "sme-p4-s5"),
)
PHASE1_COMPARISONS = (
    ("sme-a-prep8", "sme-a"),
    ("sme-a-dinv", "sme-a-prep8"),
    ("sme-a-dinv", "sme-a-svetrsv"),
    ("sme-a-dinv", "sve-a"),
    ("sme-a-svetrsv", "sme-a-prep8"),
)
PHASE2_COMPARISONS = (
    *zip(PHASE2[1:], PHASE2),
    *zip(PHASE2[2:], (PHASE2[0],) * (len(PHASE2) - 2)),
    *zip(PHASE2, ("sve-a",) * len(PHASE2)),
)
PHASE34_COMPARISONS = (
    ("sme-p3-s3", "sme-a-dinv"),
    ("sme-p3-s4", "sme-p3-s3"),
    ("sme-p3-s4", "sme-a-dinv"),
    ("sme-p4-s5", "sme-p3-s4"),
    ("sme-p4-s5", "sme-a-dinv"),
    ("sme-p3-s3", "sve-a"),
    ("sme-p3-s4", "sve-a"),
    ("sme-p4-s5", "sve-a"),
)


def sample(backend, args):
    cmd = [str(args.bin_dir / backend), str(args.dataset)]
    if args.assembled:
        cmd.extend(["--assembled-snapshot", str(args.assembled)])
    start = time.monotonic()
    result = subprocess.run(cmd, stdout=subprocess.PIPE, universal_newlines=True, check=True)
    wall = time.monotonic() - start
    if "CFD_BSR_LUSGS_PASS" not in result.stdout.splitlines():
        raise RuntimeError("Missing numerical verification for " + backend)
    fields = {}
    errors = {}
    layout = {}
    prepare_stats = {}
    prepare_fields = {
        "BSR_PREPARE_MEMORY": "prepare_memory",
        "BSR_PREPARE_NS": "prepare_ns",
        "BSR_PREPARE_RUSAGE": "prepare_rusage",
    }
    for line in result.stdout.splitlines():
        if line.startswith(("factor_seconds=", "linear_sweeps=", "BSR_SOLVE_NS ", "checked_relative_residual=")):
            fields.update(word.split("=", 1) for word in line.split() if "=" in word)
        elif line.startswith("BSR_LAYOUT "):
            layout.update(word.split("=", 1) for word in line.split()[1:])
        elif line.split(" ", 1)[0] in prepare_fields:
            tag, *values = line.split()
            prepare_stats[prepare_fields[tag]] = {
                name: int(value) for name, value in (word.split("=", 1) for word in values)
            }
        elif line.startswith("oracle_"):
            name, relative, _ = line.split()
            errors[name] = float(relative.split("=")[1])
    prepare = float(fields["factor_seconds"])
    solve = float(fields["linear_seconds"])
    return dict(wall_s=wall, prepare_s=prepare, single_sweep_s=float(fields["sweep_seconds"]),
                solve_s=solve, prepare_solve_s=prepare+solve, layout=layout,
                iterations=int(fields["linear_sweeps"]), relative_residual=float(fields["relative_residual"]),
                checked_relative_residual=float(fields["checked_relative_residual"]),
                fallback_blocks=int(fields["fallback_blocks"]), oracle_errors=errors,
                phase_ns={key: int(fields[key]) for key in ("sweep", "update", "residual", "norm")},
                **prepare_stats)


def ablation(results, comparisons, phase2=False):
    report = {}
    for candidate, baseline in comparisons:
        if candidate not in results or baseline not in results:
            continue
        samples = []
        for new, old in zip(results[candidate]["samples"], results[baseline]["samples"]):
            same_iterations = new["iterations"] == old["iterations"]
            sample = {
                "prepare_delta_s": new["prepare_s"] - old["prepare_s"],
                "single_sweep_delta_s": new["single_sweep_s"] - old["single_sweep_s"],
                "solve_delta_s": new["solve_s"] - old["solve_s"],
                "total_delta_s": new["prepare_solve_s"] - old["prepare_solve_s"],
                "total_speedup": old["prepare_solve_s"] / new["prepare_solve_s"],
            }
            if phase2:
                before, after = old["phase_ns"], new["phase_ns"]
                sweep_update_before = before["sweep"] + before["update"]
                sweep_update_after = after["sweep"] + after["update"]
                sample.update(
                    sweep_update_delta_s=(sweep_update_after - sweep_update_before) * 1e-9,
                    residual_norm_delta_s=(after["residual"] + after["norm"]
                                           - before["residual"] - before["norm"]) * 1e-9,
                    solve_speedup=old["solve_s"] / new["solve_s"],
                )
            else:
                sample["sweep_seconds_saved_per_iteration"] = (
                    (old["phase_ns"]["sweep"] - new["phase_ns"]["sweep"])
                    / old["iterations"] * 1e-9 if same_iterations and old["iterations"] else None
                )
            samples.append(sample)
        comparison = {"paired_samples": samples}
        for metric in samples[0]:
            values = [sample[metric] for sample in samples]
            comparison[f"median_{metric}"] = None if None in values else statistics.median(values)
        if not phase2:
            saved = comparison["median_sweep_seconds_saved_per_iteration"]
            comparison["estimated_break_even_iterations_from_sweep"] = (
                max(0.0, comparison["median_prepare_delta_s"]) / saved
                if saved is not None and saved > 0 else None
            )
        report[f"{candidate}_vs_{baseline}"] = comparison
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dataset", type=Path)
    parser.add_argument("--assembled", type=Path)
    parser.add_argument("--core", type=int)
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--bin-dir", type=Path, default=BIN)
    selection = parser.add_mutually_exclusive_group()
    selection.add_argument("--backends", nargs="+")
    selection.add_argument("--phase5", action="store_true",
                           help="compare FP64 residual, experimental batched SELL packing and FP32 storage")
    selection.add_argument("--prepare-ablation", action="store_true",
                           help="compare fixed S6, scratch reuse and register-cached Prepare")
    selection.add_argument("--phase34", action="store_true",
                           help="compare Phase 3 (S3/S4) and Phase 4 (S5) against Phase 1 inverse and sve-a")
    selection.add_argument("--phase2", action="store_true",
                           help="compare cumulative Phase 2 changes against the Phase 1 inverse")
    selection.add_argument("--phase1", action="store_true",
                           help="run the five Phase 1 control and experiment backends")
    args = parser.parse_args()
    args.bin_dir = args.bin_dir.resolve()
    if args.repeats < 1:
        parser.error("--repeats must be positive")
    allowed = os.sched_getaffinity(0)
    core = min(allowed) if args.core is None else args.core
    if core not in allowed:
        parser.error("CPU outside the allowed affinity mask")
    os.sched_setaffinity(0, {core})
    caps = json.loads(subprocess.check_output([str(args.bin_dir.resolve() / "probe")]))
    sve_supported = caps["has_sve"] and caps["sve_bits"] >= 320
    supported = caps["has_sme"] and caps["has_sme_f64f64"] and caps["sme_svl_bits"] >= 320
    report = dict(core=core, caps=caps, sve_supported=sve_supported, sme_supported=supported, inputs={}, results={})
    for path in (args.dataset, args.assembled):
        if path:
            digest = hashlib.sha256()
            with path.open("rb") as stream:
                for chunk in iter(lambda: stream.read(1048576), b""):
                    digest.update(chunk)
            report["inputs"][str(path)] = digest.hexdigest()
    backends = ["scalar"]
    if sve_supported:
        for name in ("sve-sweep", "sve-full", "sve-opt", "sve-a"):
            if (args.bin_dir / name).is_file():
                backends.append(name)
    if supported:
        for name in ("sme-sweep", "sme-full", "sme-opt", "sme-a", "sme-a-prep8", "sme-a-dinv", "sme-a-svetrsv"):
            if (args.bin_dir / name).is_file():
                backends.append(name)
    if supported and caps.get("has_sme_fa64"):
        backends.extend(name for name in (*PHASE2[1:], *PHASE34[1:]) if (args.bin_dir / name).is_file())
    if supported and caps.get("has_sme_fa64"):
        backends.extend(name for name in dict.fromkeys((*PHASE5[2:], *PREPARE_ABLATION))
                        if (args.bin_dir / name).is_file())
    if args.phase1 or args.phase2 or args.phase34 or args.phase5 or args.prepare_ablation:
        if args.phase1:
            requested = PHASE1
        elif args.prepare_ablation:
            requested = PREPARE_ABLATION
        else:
            phase = PHASE2 if args.phase2 else PHASE34 if args.phase34 else PHASE5
            requested = (*phase, "sve-a")
        unavailable = [name for name in requested if name not in backends]
        if unavailable:
            parser.error("backends unavailable in this build or on this CPU: " + ", ".join(unavailable))
        backends = list(requested)
    elif args.backends:
        backends = list(dict.fromkeys(name for name in args.backends if name in backends))
    for backend in backends:
        sample(backend, args)
    paired = {backend: [] for backend in backends}
    for repeat in range(args.repeats):
        offset = repeat % len(backends)
        order = backends[offset:] + backends[:offset]
        for backend in order:
            paired[backend].append(sample(backend, args))
    for backend, runs in paired.items():
        report["results"][backend] = dict(
            samples=runs,
            median_prepare_s=statistics.median(run["prepare_s"] for run in runs),
            median_single_sweep_s=statistics.median(run["single_sweep_s"] for run in runs),
            median_solve_s=statistics.median(run["solve_s"] for run in runs),
            median_prepare_solve_s=statistics.median(run["prepare_solve_s"] for run in runs),
            median_phase_ns={phase: statistics.median(run["phase_ns"][phase] for run in runs)
                             for phase in ("sweep", "update", "residual", "norm")},
        )
    if args.phase1:
        report["phase1_ablation"] = ablation(report["results"], PHASE1_COMPARISONS)
    if args.phase2:
        report["phase2_ablation"] = ablation(report["results"], PHASE2_COMPARISONS, phase2=True)
    if args.phase34:
        report["phase34_ablation"] = ablation(report["results"], PHASE34_COMPARISONS, phase2=True)
    if args.phase5:
        report["phase5_ablation"] = ablation(report["results"], PHASE5_COMPARISONS, phase2=True)
    if args.prepare_ablation:
        report["prepare_ablation"] = ablation(report["results"], PREPARE_COMPARISONS, phase2=True)
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
