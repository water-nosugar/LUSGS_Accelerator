<img src="assets/icon.svg" width="64" height="64" alt="">

# Arm SME Software Optimization for 5×5 Block LU-SGS

Pure-software Arm SME (Scalable Matrix Extension, 512-bit SVL, `smef64f64` + `smefa64`) optimization suite for unstructured-mesh 5×5 FP64 Block LU-SGS linear solvers, evaluated on real **Huawei Kunpeng 920 72F8** hardware (single-core, single-RHS) and **gem5 O3** (`kp920-72f8-aligned`, 2.0 GHz, IQ=192, ROB=384), and benchmarked against the **224 KiB `V42-Unified-0KB`** custom accelerator.

## Frozen K=3 software baseline

Use [Phase 22 v1](block-lusgs-sme/baselines/phase22-k3-v1/README.md) for fixed-topology, single-RHS K=3 comparisons. The selected program `b2-d1a-d2b` takes **34.567 ms** for 112,777 cells and **1.312 ms** for 4,338 cells on KP920 CPU 0. Each reused step includes fresh numeric preparation and three full forward/backward sweeps. The convergence runs below have a different stopping rule and timing window.

[Native results](block-lusgs-sme/results/kp920-p22/report.md) · [Source, binaries and logs](block-lusgs-sme/baselines/phase22-k3-v1.tar.xz) · [Archive checksum](block-lusgs-sme/baselines/phase22-k3-v1.tar.xz.sha256)

## Repository Structure

```text
.
├── README.md                              # Project overview & unified results summary
├── block-lusgs-sme/
│   ├── README.md                          # Detailed backend notes & reproduction guide
│   ├── build.sh                           # Cross-compile all native + gem5 backends
│   ├── package.sh                         # Bundle native benchmark kit for KP920
│   ├── run.py                             # Native KP920 paired benchmark & ablation runner
│   ├── run_phase5_gem5.py                 # gem5 O3 / Atomic / multi-SVL validation runner
│   ├── src/                               # Full ablation C & AArch64 SVE/SME assembly sources
│   └── results/
│       ├── summary/                       # Final unified report, JSON & HTML comparison chart
│       ├── kp920-unified/                 # Same-batch 9-way KP920 12-repeat paired raw JSONs
│       ├── gem5-o3-unified/               # Unified gem5 O3 JSONs & logs (4,338 all 9; 112,777 key 6)
│       └── ablations/                     # Phase 0–5 & Prepare ablations + overflow/SVL regressions
└── spmv_test/                             # Phase 0 KP920 SME microarchitecture probes & 5×5/8×8 SpMV
```

## Optimization Progression (Single-Core, Single-RHS)

| Stage | Backend | Key Technique |
|---|---|---|
| Baseline | `sve-a` / `sme-a` | Independent SVE-512 baseline & original SME-TRSV baseline |
| Phase 1 | `sme-a-prep8` → `sme-a-dinv` | 8-Tile interleaved Prepare + **explicit $D_i^{-1}$** replacing ZA TRSV (4+4 tile ping-pong) |
| Phase 2 | `sme-a-dinv-{pp8,stream,align,pf}` | Persistent streaming domain, fused `x += dq`, 64 B vector stride, prefetch ablation |
| Phase 3 | `sme-p3-s3` → `sme-p3-s4` | **B=2 (`p2=vl2`) FusedForward** eliminating 90% residual sweeps + in-ZA 5×5×5 pre-transformation $(\bar{L}, \bar{U}) = (D^{-1}L, D^{-1}U)$ |
| Phase 4 | `sme-p4-s5` → `sme-p4-s5-res` | In-level degree-sorted **SELL-4 AoSoA** single stream + unrolled `deg==3` fast path + contiguous row-major FP64 exact residual check |
| Phase 5 | **`sme-p5-s6`** *(shipping default)* | **FP32 off-diagonal storage** with FP64 SME accumulation & FP64 exact verification/refinement + VL-agnostic `TRN1/TRN2` B=2 pairing + Prepare scratch reuse & $D^{-1}$ register caching |

## Historical convergence results

All native KP920 runs are single-core (`Core 0` for 4,338; `Core 1` for 112,777), 12-repeat rotated paired medians in the same batch (`block-lusgs-sme/results/kp920-unified/`). All gem5 O3 runs use `kp920-72f8-aligned` (`IQ=192, ROB=384, 2.0 GHz`). Every run passes independent FP64 residual verification (`4,338`: 7 sweeps, `≤ 3.28e-7`; `112,777`: 10 sweeps, `≤ 2.31e-7`, 23 pivot fallbacks).

### 1. Explicit Inverse (`sme-a-dinv`) Single-Step Ablation (KP920 12-Repeat Paired)

| Mesh | Comparison | ΔPrepare | ΔSolve | ΔTotal | End-to-End Speedup | Wins |
|---|---|---:|---:|---:|---:|---:|
| 4,338 | `sme-a-dinv` vs original `sme-a` | `-0.322 ms` | `-0.817 ms` | `-1.247 ms` | **1.114×** | 12/12 |
| 4,338 | `sme-a-dinv` vs `sme-a-prep8` *(pure inverse)* | `+0.242 ms` | `-0.627 ms` | `-0.359 ms` | **1.033×** | 10/12 |
| 112,777 | `sme-a-dinv` vs original `sme-a` | `+3.172 ms` | `-36.095 ms` | `-33.118 ms` | **1.087×** | 12/12 |
| 112,777 | `sme-a-dinv` vs `sme-a-prep8` *(pure inverse)* | `+7.409 ms` | `-26.225 ms` | `-18.838 ms` | **1.050×** | 12/12 |

### 2. End-to-End Comparison: KP920 Native vs gem5 O3 vs 224 KiB `V42-Unified-0KB`

#### 4,338 Cells (7 Sweeps, `Prepare + Solve` in ms)

| Variant | KP920 Prep | KP920 Solve | **KP920 Total** | vs `sme-a` | vs `sve-a` | O3 Prep | O3 Solve | **O3 Total** | vs `sme-a` | vs `sve-a` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `sve-a` | 3.262 | 6.374 | **9.623** | 1.27× | 1.00× | 1.256 | 6.272 | **7.528** | 1.21× | 1.00× |
| `sme-a` *(baseline)* | 4.211 | 7.802 | **12.121** | 1.00× | 0.79× | 1.850 | 7.279 | **9.130** | 1.00× | 0.82× |
| `sme-a-prep8` | 3.635 | 7.631 | **11.232** | 1.09× | 0.86× | 11.052 | 7.291 | **18.343** | 0.50× | 0.41× |
| `sme-a-dinv` | 3.881 | 6.994 | **10.889** | 1.11× | 0.88× | 11.442 | 5.286 | **16.728** | 0.55× | 0.45× |
| `sme-p3-s3` | 3.687 | 5.114 | **8.780** | 1.38× | 1.08× | 9.901 | 2.689 | **12.590** | 0.73× | 0.60× |
| `sme-p3-s4` | 3.709 | 4.567 | **8.287** | 1.46× | 1.13× | 9.296 | 2.062 | **11.358** | 0.80× | 0.66× |
| `sme-p4-s5` | 3.999 | 3.862 | **7.846** | 1.53× | 1.20× | 7.860 | 2.088 | **9.948** | 0.92× | 0.76× |
| `sme-p4-s5-res` | 4.207 | 3.404 | **7.598** | 1.57× | 1.22× | 8.128 | 2.310 | **10.439** | 0.87× | 0.72× |
| **`sme-p5-s6`** *(best SW)* | **3.880** | **2.615** | **6.605** | **1.88×** | **1.46×** | **2.516** | **2.298** | **4.814** | **1.90×** | **1.56×** |
| **`V42-Unified-0KB`** *(224 KiB)* | — | — | — | — | — | **0.503** | **0.664** | **1.167** | **7.83×** | **6.45×** |
| `V42` *(530 KiB ref)* | — | — | — | — | — | 0.503 | 0.618 | 1.121 | 8.15× | 6.72× |

#### 112,777 Cells (10 Sweeps, `Prepare + Solve` in ms)

| Variant | KP920 Prep | KP920 Solve | **KP920 Total** | vs `sme-a` | vs `sve-a` | O3 Prep | O3 Solve | **O3 Total** | vs `sme-a` | vs `sve-a` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `sve-a` | 67.574 | 288.414 | **356.277** | 1.16× | 1.00× | 61.128 | 335.752 | **396.880** | 1.16× | 1.00× |
| `sme-a` *(baseline)* | 82.065 | 331.077 | **413.210** | 1.00× | 0.86× | 83.915 | 377.807 | **461.722** | 1.00× | 0.86× |
| `sme-a-prep8` | 77.867 | 320.920 | **398.733** | 1.04× | 0.89× | — | — | — | — | — |
| `sme-a-dinv` | 85.280 | 294.839 | **380.107** | 1.09× | 0.94× | 533.826 | 310.060 | **843.886** | 0.55× | 0.47× |
| `sme-p3-s3` | 79.321 | 237.661 | **317.411** | 1.30× | 1.12× | — | — | — | — | — |
| `sme-p3-s4` | 81.791 | 208.177 | **289.967** | 1.42× | 1.23× | 273.446 | 182.923 | **456.368** | 1.01× | 0.87× |
| `sme-p4-s5` | 92.137 | 187.049 | **279.279** | 1.48× | 1.28× | — | — | — | — | — |
| `sme-p4-s5-res` | 92.817 | 161.416 | **254.196** | 1.62× | 1.40× | 246.197 | 181.345 | **427.542** | 1.08× | 0.93× |
| **`sme-p5-s6`** *(best SW)* | **82.131** | **141.302** | **223.302** | **1.85×** | **1.59×** | **86.748** | **195.876** | **282.624** | **1.63×** | **1.40×** |
| **`V42-Unified-0KB`** *(224 KiB)* | — | — | — | — | — | **22.330** | **57.274** | **79.603** | **5.80×** | **4.99×** |
| `V42` *(530 KiB ref)* | — | — | — | — | — | 22.313 | 55.692 | 78.005 | 5.92× | 5.09× |

> **Note on gem5 O3 intermediate Prepare times**: `sme-a-prep8` through `sme-p4-s5-res` emit direct ZA memory stores (`ST1D {za*v}`) during Prepare, which gem5's O3 ISA marks non-speculative (serializing at ROB head). Both `sme-a` and final `sme-p5-s6` (`MOVA + FCVT + ST1W`) avoid this artifact, matching native KP920 end-to-end speedups closely.

See [block-lusgs-sme/results/summary/report.md](block-lusgs-sme/results/summary/report.md) and [block-lusgs-sme/results/summary/comparison.html](block-lusgs-sme/results/summary/comparison.html) for full details and charts.

## Quick Start: Build & Reproduce

Requirements: `aarch64-linux-gnu-gcc` and `llvm-mc-15` (for AArch64 SME assembly).

```bash
# 1. Build all native & gem5 LU-SGS backends
cd block-lusgs-sme && bash build.sh

# 2. Run the 9-way unified paired benchmark on KP920 72F8
python3 run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr --core 0 --repeats 12 \
  --backends sve-a sme-a sme-a-prep8 sme-a-dinv sme-p3-s3 sme-p3-s4 sme-p4-s5 sme-p4-s5-res sme-p5-s6

# 3. Run unified gem5 O3 evaluation (requires kp920-72f8-aligned gem5 simulator)
python3 run_phase5_gem5.py --bin-dir bin --output results/gem5-o3-local --cpu o3 \
  --datasets 4338 --backends sve-a sme-a sme-a-prep8 sme-a-dinv sme-p3-s3 sme-p3-s4 sme-p4-s5 sme-p4-s5-res sme-p5-s6

# 4. Build Phase 0 microarchitecture probes & SpMV microbenchmark
cd ../spmv_test && bash build.sh && (cd fmopa && bash build.sh)
```
