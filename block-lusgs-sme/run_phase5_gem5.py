#!/usr/bin/env python3
"""Repeat the Phase 5 native ablation in gem5 and validate each timed ROI."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
STUDY = ROOT / "work/kp920-72f8-aligned"
WRAPPER = ROOT / "gem5/projects/cfd_dsa/configs/lusgs/run_cfd_bsr_study.py"
PROFILE = "kp920-72f8-aligned"
BACKENDS = ("sme-a-dinv", "sme-p4-s5", "sme-p4-s5-res", "sme-p4-s5-pack", "sme-p5-s6", "sve-a")
BASELINE_BACKENDS = ("sme-a", "sme-a-prep8")
PREPARE_BACKENDS = ("sme-p5-s6-fixed", "sme-p5-s6-scratch", "sme-p5-s6-factor", "sme-p5-s6-combined")
B2_BACKENDS = ("sme-p3-s3", "sme-p3-s4", "sme-p4-s5", "sme-p4-s5-res",
               "sme-p4-s5-pack", "sme-p5-s6", *PREPARE_BACKENDS)
CASES = {
    "smoke": ("work/fastsolver-bsr-server-core0/smoke/mixed.cfd5bsr", None, 6, 1),
    "4338": ("work/fastsolver-bsr-first-opt/solverfilename11-step10-4338.cfd5bsr",
             "work/fastsolver-bsr-retest/4338.raw.bsr", 7, 0),
    "112777": ("work/fastsolver-bsr-step1/solverfilename11-step10.cfd5bsr",
               "work/fastsolver-bsr-step1/solverfilename11-step10.raw.bsr", 10, 23),
}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def number(output, pattern):
    match = re.search(pattern, output, re.MULTILINE)
    if not match:
        raise ValueError(f"missing {pattern!r}")
    return float(match[1])


def read_run(log, directory, backend, iterations, fallbacks, cpu, hashes, sme_svl_bits):
    output = log.read_text()
    if "CFD_BSR_LUSGS_PASS" not in output.splitlines():
        raise ValueError(f"guest did not pass: {log}")
    if "BSR_ROI_ORDER prepare,sweep,solve" not in output.splitlines():
        raise ValueError(f"guest ROI order changed: {log}")
    manifest = json.loads((directory / "resolved_experiment.json").read_text())
    settings = manifest["cpu_study_settings"]
    if (manifest["target_profile"] != PROFILE or settings["study_cpu"] != cpu
            or manifest["guest_sha256"] != hashes["guest"]
            or settings["simulator_sha256"] != hashes["simulator"]
            or settings["payload_sha256"] != hashes["payload"]
            or settings["assembled_sha256"] != hashes["snapshot"]):
        raise ValueError(f"input or executable provenance changed: {log}")
    oracle = {field: number(output, rf"^oracle_{field} relative_l2=(\S+)")
              for field in ("y", "dq", "residual")}
    sweep_tol = 1e-6 if backend.startswith("sme-p5-s6") else 1e-12
    relative = number(output, r"^checked_relative_residual=(\S+)")
    if (number(output, r"^linear_sweeps=(\d+)") != iterations
            or number(output, r"^fallback_blocks=(\d+)") != fallbacks
            or not all(0 <= error <= sweep_tol for error in (oracle["y"], oracle["dq"]))
            or not 0 <= oracle["residual"] <= 1e-12 or not 0 <= relative <= 1e-6):
        raise ValueError(f"numerical or iteration regression: {log}")

    blocks = (directory / "stats.txt").read_text().split("Begin Simulation Statistics")[1:]
    if len(blocks) != 4:
        raise ValueError(f"expected three timed ROIs and final stats: {log}")
    roi_ms = {
        phase: number(block, r"^simTicks\s+(\d+)") * 1e3 / number(block, r"^simFreq\s+(\d+)")
        for phase, block in zip(("prepare", "single_sweep", "solve"), blocks)
    }
    roi_ms["total"] = roi_ms["prepare"] + roi_ms["solve"]
    phases = re.search(r"^BSR_SOLVE_NS (.+)$", output, re.MULTILINE)
    phase_ms = {name: int(value) / 1e6
                for name, value in (item.split("=") for item in phases[1].split())}
    memory = re.search(r"^BSR_PREPARE_MEMORY (.+)$", output, re.MULTILINE)
    prepare_memory = ({name: int(value) for name, value in
                       (item.split("=") for item in memory[1].split())} if memory else None)
    if sme_svl_bits is not None:
        lanes = number(output, r"^BSR_LAYOUT .*\bfp64_lanes=(\d+)")
        if lanes * 64 != sme_svl_bits:
            raise ValueError(f"requested SME vector length was not active: {log}")
    # CNTVCT can be unavailable in SE mode. Use the simulator ROI totals in that case.
    return dict(cpu=cpu, profile=PROFILE, roi_ms=roi_ms, phase_ms=phase_ms if any(phase_ms.values()) else None,
                iterations=iterations, prepare_memory=prepare_memory, sme_svl_bits=sme_svl_bits,
                first_relative_residual=number(output, r"^linear_sweeps=.* first_relative_residual=(\S+)"),
                checked_relative_residual=relative, oracle=oracle, hashes=hashes)


def simulate(args, case, backend, simulator_hash, case_files):
    dataset, snapshot, iterations, fallbacks = CASES[case]
    input_path = ROOT / dataset
    snapshot_path = ROOT / snapshot if snapshot else None
    binary = args.bin_dir / (backend + "-gem5")
    hashes = dict(simulator=simulator_hash, guest=sha256(binary), **case_files[case])
    label = f"{args.cpu}-{case}-{backend}"
    wrapper = [WRAPPER]
    if args.sme_svl_bits is not None:
        label += f"-svl{args.sme_svl_bits}"
        wrapper = [Path(__file__).resolve(), str(args.sme_svl_bits)]
    directory = args.output / label
    log = args.output / (label + ".log")
    command = [
        args.simulator, f"--outdir={directory}", *wrapper, "--target-profile", PROFILE,
        "--cpu", args.cpu, "--max-ticks", "8000000000000", "--binary", binary,
        "--dataset", input_path,
    ]
    if snapshot_path:
        command.extend(["--assembled-snapshot", snapshot_path])
    with log.open("xb") as stream:
        subprocess.run(command, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT, check=True)
    result = read_run(log, directory, backend, iterations, fallbacks, args.cpu, hashes, args.sme_svl_bits)
    (args.output / (label + ".json")).write_text(json.dumps(result, indent=2, allow_nan=False) + "\n")
    print(f"{label} PASS, total {result['roi_ms']['total']:.6f} ms", flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--simulator", type=Path, default=STUDY / "bin/gem5-sme-ooo.opt")
    parser.add_argument("--cpu", choices=("atomic", "o3"), default="o3")
    parser.add_argument("--datasets", nargs="+", choices=CASES, required=True)
    parser.add_argument("--backends", nargs="+", choices=tuple(dict.fromkeys((*BASELINE_BACKENDS, *BACKENDS, *B2_BACKENDS))),
                        default=BACKENDS)
    parser.add_argument("--sme-svl-bits", type=int, choices=(512, 1024, 2048),
                        help="override SME vector length for a B=2 correctness run")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if args.sme_svl_bits is not None and any(backend not in B2_BACKENDS for backend in args.backends):
        parser.error("--sme-svl-bits requires B=2 backends")
    args.bin_dir, args.output, args.simulator = (
        path.resolve() for path in (args.bin_dir, args.output, args.simulator))
    args.output.mkdir(parents=True, exist_ok=True)
    case_files = {}
    for case in args.datasets:
        dataset, snapshot, _, _ = CASES[case]
        with (ROOT / dataset).open("rb") as stream:
            payload_hash = stream.read(96)[64:].hex()
        case_files[case] = {"payload": payload_hash,
                            "snapshot": sha256(ROOT / snapshot) if snapshot else None}
    simulator_hash = sha256(args.simulator)
    failures = []
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending = {pool.submit(simulate, args, case, backend, simulator_hash, case_files): (case, backend)
                   for case in args.datasets for backend in args.backends}
        for future in as_completed(pending):
            try:
                future.result()
            except (OSError, ValueError, subprocess.CalledProcessError) as error:
                label = "/".join(pending[future])
                failures.append(label)
                print(f"{label} FAILED: {error}", flush=True)
    return bool(failures)


def run_with_vector_length():
    bits = int(sys.argv.pop(1))
    sys.path.insert(0, str(WRAPPER.resolve().parents[1]))
    import kp920_72f8_aligned_profile

    kp920_72f8_aligned_profile.SME_QUADS = bits // 128
    sys.argv[0] = str(WRAPPER)
    runpy.run_path(str(WRAPPER), run_name="__m5_main__")


if __name__ == "__m5_main__":
    run_with_vector_length()
elif __name__ == "__main__":
    raise SystemExit(main())
