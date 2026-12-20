# Arm SME 上的 5×5 Block LU-SGS

## 当前软件基线 · Phase 22 v1

后续固定拓扑 K=3 对照统一使用 [`b2-d1a-d2b`](baselines/phase22-k3-v1/README.md)。KP920 单核、单 RHS 的复用步包含一次完整数值 Prepare 与三轮前后扫。112,777 单元为 **34.567 ms**，4,338 单元为 **1.312 ms**。FP64 求逆与 SME 变换，FP32 存储和成对 SVE 扫掠，原序 FP64 输出。首步建表、11 步均摊、诊断实验单列。

[正式结果](results/kp920-p22/baseline.csv) · [逐项消融](results/kp920-p22/ablation.csv) · [实验报告](results/kp920-p22/report.md) · [冻结归档](baselines/phase22-k3-v1.tar.xz)

```bash
bash baselines/phase22-k3-v1/check.sh        # 核验源码和日志，复算全部表格
bash baselines/phase22-k3-v1/check.sh rebuild # 临时目录重建并对照真机哈希
bash build_phase22.sh                       # 生成 bin/p22/b2-d1a-d2b
```

本地输入包 `bin/releases/phase22-k3-v1-inputs.tar.gz` 单独保管，不进入 Git。离线复算仅需冻结归档。在空目录解压归档后，把输入包解到归档的 `native/` 下即可按[复测说明](baselines/phase22-k3-v1/README.md)验证数据并在 KP920 运行。后续修改请使用新实验名，保留冻结归档和哈希清单。

## 历史测试

固定拓扑、每步重算数值 Prepare 并固定执行三轮的真机测试见 [Phase 17B2/B3 的跨列流水和邻居提前读取](results/kp920-p17b/report.md)、[Phase 17 的 Solve 寻址和预取消融](results/kp920-p17/report.md)、[Phase 16 的求逆与变换分片融合](results/kp920-p16/report.md)、[Phase 15 的 Solve 与 Transform 消融](results/kp920-p15/report.md)及 [Phase 14 基线](results/kp920-p14/report.md)。该模式不计算残差，与下文的收敛测试分开统计。

## 1e−6 收敛测试的实验边界

从 FASTSolver 已组装的一个时间步快照开始，到收敛解和独立残差校验结束。外层 CFD 网格生成、通量组装和多个物理时间步不计入线性求解。程序单进程、单线程。SME 指 Arm 架构的 Streaming Mode 和 ZA。仓库里的 V37 是另一条 gem5 自定义控制器路径，其成绩单独记录。

## 算法和实现

1. 读取 CFD5BSR1、核对有效载荷 SHA-256 和分层依赖。有原始 CFD5RAW1 时用 `--assembled` 检查块映射，并从原始槽位取数。
2. 对每个 5×5 对角块做一次 LU 分解，快路径触发主元门限时回退到带选主元的分解。保存因子供各次迭代使用。
3. 从零解开始，依次求解 `(D+L)y=r`、`(D+U)δ=Dy`，更新 `x += δ`，重算 `r=b−Ax` 及二范数。相对残差达到 1e-6 或完成 100 次迭代时退出，未收敛返回失败。
4. 三个后端共用数据读入和迭代控制。`scalar` 是标量参考。`sme-sweep` 使用既有 SME 分解及双向扫掠，残差走标量。`sme-full` 另外保留列主序原始对角块，复用已打包的 L/U。新增残差内核逐段扣除 D、L、U 对 x 的贡献，每个块用 5 条 FP64 FMOPS 更新 ZA 中的 5 个残差分量。上三角采用反向物理行。向量更新、范数和异常主元回退均在 CPU 常规指令路径执行。
5. 预热用的独立扫掠与数据集中的 y、δ 参考向量逐项比较。求解结束后，标量路径重新计算最终真实残差。要求扫掠相对 L2 误差 ≤1e-12，后端残差与标量重算之差相对 RHS ≤1e-12，重算的相对残差 ≤1e-6。

源文件从项目的 `gem5/projects/cfd_dsa/benchmarks/lusgs` 中取出，用于独立构建。原生能力探针沿用 `work/fastsolver-bsr-fourth-opt/real-hw-kit/src`。新增逻辑在 `src/residual.S`、`src/cfd_bsr_sme.c`、阶段计时、终值校验和运行脚本中。

## 本机准备

在本目录运行。构建使用系统 cc、aarch64-linux-gnu-gcc 和 llvm-mc-15，可通过 ARM_CC 和 LLVM_MC 指定后两者。静态 AArch64 程序可在目标机直接启动。

```bash
./build.sh
bin/host-scalar ../work/fastsolver-bsr-first-opt/solverfilename11-step10-4338.cfd5bsr \
  --assembled-snapshot ../work/fastsolver-bsr-retest/4338.raw.bsr
./package.sh
```

默认包包含 4 单元回退算例和 4,338 单元快照。用 `./package.sh --full` 生成同时含 112,777 单元数据的包。可在项目根目录运行下列命令复核小算例的 SME 指令路径。

```bash
gem5/build/cfd_dsa/v37-bsr-optimized/gem5.opt -d /tmp/lusgs-sme-smoke \
  gem5/projects/cfd_dsa/configs/lusgs/run_cfd_bsr_study.py \
  --binary "$PWD/block-lusgs-sme/bin/sme-full-gem5" \
  --dataset "$PWD/work/fastsolver-bsr-server-core0/smoke/mixed.cfd5bsr" \
  --target-profile=server-core0
```

## 服务器执行顺序

1. 把压缩包传到 huawei 上的独立实验目录并解压。在解压目录执行下列命令。目标机需要 Linux AArch64 和 Python 3。将探针及各后端固定在同一个允许使用的 CPU 上，默认取当前 affinity 中编号最小的核心，亦可用 `--core` 指定。
2. 先用 4 单元覆盖选主元回退，再跑 4,338 单元真实快照。探针通过 Linux HWCAP2 检查 SME、SME_F64F64 和当前 streaming vector length。此内核需至少 5 个 FP64 lane。条件不足时仅执行标量，JSON 会明确给出 `sme_supported: false`。
3. 两个小规模算例通过后，用全量包测 112,777 单元。每个后端预热一次，正式重复五次，逐次保存迭代数、残差、回退数、误差及阶段耗时。任一数值校验或进程失败，脚本返回非零。

```bash
sha256sum -c SHA256SUMS
python3 run.py data/smoke.cfd5bsr --repeats 1 > smoke.json
python3 run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr > result-4338.json
# 全量包
python3 run.py data/112777.cfd5bsr --assembled data/112777.raw.bsr > result-112777.json
```

主指标为同输入、同核的 `median_prepare_solve_s`，即逐样本相加 Prepare 与 Solve 的耗时，再取中位数。每个样本启动独立进程，在 Prepare 计时前读取并核验输入，附带原始 BSR 快照时也在此时构建块槽位映射。Prepare 与 Solve 之间有一次单独计时的 sweep 校验，它会预热 Solve 的数据。可用基线中位数除以候选中位数计算加速比。进程 `wall_s` 涵盖文件读取、快照映射、独立 sweep、输出校验与进程开销。`phase_ns` 用于分析 sweep、update、residual 和 norm。

若目标 CPU 缺少上述原生能力，标量结果仍可作为真机参考。SME 路径可以在配置了 SME 的 gem5 中单独测量，报告须注明仿真配置。V37 扩展另用项目既有 V37 guest 和控制器配置运行。

## Phase 0 和 Phase 1 单核实验

在仓库构建机上运行 `./package.sh --phase01 --full`，生成包含两套真实网格、冒烟算例、真机探针、SpMV 和五个消融后端的 `block-lusgs-sme-phase01-full.tar.gz`。只测 4,338 单元时可去掉 `--full`。默认用 `ZA_IO=direct` 构建。若真机转置探针显示 Z 寄存器加 MOVA 更快，可用 `ZA_IO=mova` 重建整组 Phase 1 后端，JSON 的 `layout.za_io` 会记录构建选择。

把包解压到目标机后，在同一物理核心完成探针、SpMV 和小网格实验。探针需要用户态 CPU cycles PMU 可用。

```bash
sha256sum -c SHA256SUMS
taskset -c 0 ./spmv/phase0_measure > phase0-cycles.csv
python3 spmv/prepare.py data/4338.raw.bsr data/4338.cfd5bsr
taskset -c 0 ./spmv/bench bsr5.bin > 5.csv 2> 5.log
taskset -c 0 ./spmv/bench bsr8.bin > 8.csv 2> 8.log
python3 spmv/summarize.py > spmv-summary.json

python3 run.py data/smoke.cfd5bsr --core 0 --repeats 1 --phase1 > smoke-phase1.json
python3 run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr --core 0 --phase1 > 4338-phase1.json
python3 run.py data/112777.cfd5bsr --assembled data/112777.raw.bsr --core 1 --phase1 > 112777-phase1.json
```

| 后端 | Prepare | Sweep 的对角求解 |
| --- | --- | --- |
| `sme-a` | 原实现 | ZA TRSV |
| `sme-a-prep8` | ZA 转置，8 Tile Crout LU | ZA TRSV |
| `sme-a-dinv` | 同样的转置和 LU，额外解 5×5 单位阵 | 4+4 Tile 计算显式逆矩阵乘向量 |
| `sme-a-svetrsv` | 与 `sme-a-prep8` 相同 | Streaming SVE TRSV |
| `sve-a` | SVE 基线 | SVE TRSV |

Phase 1 三个变体使用相同的非对角 MVM、4 Tile 尾部、残差和解更新代码。调度按依赖层推进。显式逆版在层内延后第二组的写回，并在离开当前层之前完成写回。选主元块和每次 Prepare 最后不足八个单元的尾部复用标量因子分解。显式逆的标量路径以置换后的单位阵计算逆列，扫掠时直接读取逆块。

`--phase1` 每个后端预热一次，每轮轮换执行次序。JSON 中 `sme-a-dinv_vs_sme-a-prep8` 给出显式逆的配对消融，`sme-a-dinv_vs_sme-a-svetrsv` 给出对 Streaming SVE TRSV 的配对消融。负的时间差表示候选更快。先看 `median_total_delta_s`，再看 Prepare 增量和 Sweep 节省。估算回本轮数用额外 Prepare 时间除以每轮 Sweep 节省。迭代轮数不同或 Sweep 无收益时该估算留空，端到端仍按实际收敛时间计算。单轮验证 Sweep 的时间另外记录为 `single_sweep_s`。

本地 gem5 可用任一 `bin/sme-a*-gem5` 二进制替换上文的模拟 guest，并指定 `kp920-72f8-aligned` profile。仿真与 QEMU 用于数值校验。求逆收益及回本轮数取自 KP920 上的配对样本。

## Phase 2 显式求逆的逐项消融

Phase 2 沿用 FP64 显式逆、原稀疏拓扑和单右端项。使用 `build.sh` 交叉构建，把对应后端和 `probe` 放到真机的 `bin/`，再运行 `run.py --phase2`。Phase 2 后端需要 SME_FA64。脚本同核轮换运行下列后端及独立 `sve-a` 参考。

| 后端 | 本步增量 |
| --- | --- |
| `sme-a-dinv` | Phase 1 显式逆对照 |
| `sme-a-dinv-pp8` | D+L 与 U 残差各用 4+4 Tile 双缓冲，在流模式内归约范数 |
| `sme-a-dinv-stream` | 前扫、后扫、残差和收敛检查共享一个流模式域，后扫写出修正量时更新解 |
| `sme-a-dinv-align` | 以 64 B 对齐、64 B 步长存储五类工作向量 |
| `sme-a-dinv-pf` | 增加 CSR 前瞻预取，向量提前四条边，矩阵块提前三条边 |

```bash
python3 run.py data/smoke.cfd5bsr --core 0 --repeats 1 --phase2 > smoke-phase2.json
python3 run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr --core 0 --repeats 12 --phase2 > 4338-phase2.json
python3 run.py data/112777.cfd5bsr --assembled data/112777.raw.bsr --core 1 --repeats 12 --phase2 > 112777-phase2.json
```

比较 Solve 内的 `sweep + update` 和 `residual + norm`。融合更新计入 Sweep，流模式阶段用架构计数器记录，完整 Solve 仍用单调时钟计时。对齐向量的分配、打包和解包均计入 Solve。独立的 `single_sweep_s` 仍用于 Phase 1 紧密向量入口的参考向量校验。Phase 2 的迭代路径由其最终解的独立标量残差和后端残差交叉校验。

## Phase 5 混合精度与残差核验

`sme-p4-s5-res` 保留 FP64 SELL-4，使用原始快照的物理 CSR 行顺序核验 `b - Ax`。程序先逐块验证原始快照与求解输入一致。缺少原始快照时沿用拆分矩阵核验。`sme-p4-s5-pack` 是分批生成 SELL 槽位的消融后端。

`sme-p5-s6` 沿用 S5 的 SELL 打包顺序，只将预变换后的非对角系数存为 FP32。Sweep 读取系数后升为 FP64，ZA 累加、对角逆、求解向量和真实残差都维持 FP64。遇到 FP32 溢出时，Prepare 回退到 FP64 存储。融合残差满足阈值后，原矩阵 FP64 核验决定是否继续精化。最终解还由独立标量例程核验。单次 Sweep 的参考阈值在使用 FP32 存储时为 `1e-6`，独立残差例程的对照阈值为 `1e-12`。

```bash
python3 block-lusgs-sme/run.py data/4338.cfd5bsr \
  --assembled data/4338.raw.bsr --core 0 --repeats 12 --phase5

python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --output work/phase5-gem5-o3 --cpu o3 --datasets 4338
```

真机与 gem5 使用相同的求解算法和输入。gem5 在 Prepare、独立 Sweep、Solve 分别记录 ROI，端到端时间取 Prepare 与 Solve 之和。仿真使用 `kp920-72f8-aligned` 的 O3 乱序模型。绝对耗时与加速比均按实际测量平台报告。

## S6 Prepare 消融与向量长度回归

| 后端 | Prepare 改动 |
| --- | --- |
| `sme-p5-s6-fixed` | B=2 向量长度修复，使用原 Prepare |
| `sme-p5-s6-scratch` | 复用求解向量空间保存 Prepare 的逆置换、主元标记与临时槽位 |
| `sme-p5-s6` | 默认后端，在 scratch 版上增加预变换的逆块寄存器复用 |
| `sme-p5-s6-factor` | 在 scratch 版上增加 LU/TRSM 的单位矩阵行复用和共享列索引 |
| `sme-p5-s6-combined` | 同时使用两项内核改动 |

所有变体的 B=2 前扫均用 `TRN1/TRN2` 按奇偶分量交织两个向量。每次推进一对元素，确保第 5 个分量的索引与 SME 向量长度无关。

`BSR_PREPARE_MEMORY` 的 `arena_bytes` 是求解器主工作区的映射请求，`solver_peak_requested_bytes` 还计入同时存活的后端上下文和显式临时分配。两者都以字节计，独立于输入快照、测试驱动工作区和分配器开销。`BSR_PREPARE_RUSAGE` 来自真机 Linux，记录 Prepare 结束时的进程峰值 RSS 和 Prepare 期间的缺页增量。`BSR_PREPARE_NS` 记录布局规划、映射与初始化、对角逆、索引及尾块打包、SELL 主体预变换和 FP32 校验的耗时。各阶段包括执行期间产生的首次缺页。

```bash
python3 block-lusgs-sme/run.py data/4338.cfd5bsr \
  --assembled data/4338.raw.bsr --core 0 --repeats 25 --prepare-ablation

python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --output work/prepare-gem5-o3 --cpu o3 --datasets 4338 \
  --backends sme-p5-s6-fixed sme-p5-s6-scratch sme-p5-s6 sme-p5-s6-factor sme-p5-s6-combined

python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --output work/b2-svl-regression --cpu o3 --datasets 4338 \
  --backends sme-p3-s3 sme-p3-s4 sme-p5-s6 --sme-svl-bits 1024
```


## Phase 7 固定三轮与跨时间步 Prepare

| 后端 | 消融项 |
| --- | --- |
| `sme-p6-d2-nopst` | 去掉 v2 求逆内核的输出写预取 |
| `sme-p7-adaptive-prep` | 按单元数选择求逆内核，保留原 Solve |
| `sme-p7-single` | 第 2、3 轮用单向量前扫，固定三轮内省去后扫范数累加 |
| `sme-p7-init` | 第 1 轮直接保存解，省去清零与读取旧解 |
| `sme-p7` | 向量化工作向量的打包和解包 |
| `sme-p7-s4` | CSR FP32 非对角块，共用 L/U 对角逆，交错发射彼此独立的 ZA 计算、读回与窄化写出 |

`sme-p7` 在 16,384 单元以下使用原 8 路 SVE gather，在较大网格使用带写预取的 v2。该阈值在两个实测端点之间取值。求解使用 FP64 累加。固定三轮的第 2、3 轮按依赖层原地生成 `w = neg_z + y`，后续层用 `-Lbar*w` 得到前扫解。`--tol 1e-6` 继续使用 B=2 及原矩阵 FP64 残差核验。

`--warm-reprepare` 在 `sme-p7`、`sme-a` 与 `sve-a` 上先完成一次完整 Prepare，记录 `warm_initial_seconds`，然后计时下一步的数值刷新。刷新核对结构数组内容，重算所有数值因子和非对角块，复用已分配的工作区。SME SELL 路径额外保存重排和块槽位。在同一拓扑首次遇到 FP32 溢出时，更新会重建 FP64 工作区，之后继续复用该工作区。公开 API 允许替换系数数组。调用者需要在刷新成功后才执行 Solve。

`median_prepare_solve_s` 是逐样本 Prepare 与三轮 Solve 相加后的中位数。Warm Prepare 计入拓扑核对。首步完整 Prepare、独立校验 Sweep、读入快照以及 Solve 之后的标量校验各有独立口径。

```bash
./block-lusgs-sme/build.sh
python3 block-lusgs-sme/run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr \
  --core 0 --repeats 12 --fixed-sweeps 3 --phase7
python3 block-lusgs-sme/run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr \
  --core 0 --repeats 12 --fixed-sweeps 3 --warm-reprepare --backends sme-a sve-a sme-p7
python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --cpu o3 --datasets 4338 112777 --fixed-sweeps 3 --backends sme-p6-d2 sme-p7 sme-p7-s4 \
  --output work/phase7-o3-cold
python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --cpu o3 --datasets 4338 112777 --fixed-sweeps 3 --warm-reprepare --backends sme-a sve-a sme-p7 \
  --output work/phase7-o3-warm
```

## Phase 8 单次冷启动 K=3 真机消融

用 `./build_phase8.sh` 单独构建，或执行 `./build.sh`。把 `bin/probe`、`bin/sme-p7-once`、`bin/sme-p8{a,b,c}`、`bin/test-sme-p{7-once,8a,8b,8c}`、`run.py` 和两套输入放到真机同一目录树。进入该目录运行以下命令。

```bash
set -e
for b in bin/test-sme-p{7-once,8a,8b,8c}; do taskset -c 0 "$b"; done
for n in 4338 112777; do
    python3 run.py data/$n.cfd5bsr --assembled data/$n.raw.bsr \
        --phase8 --fixed-sweeps 3 --core 0 --repeats 16 > "$n.json"
done
```

`--phase8` 固定三轮，禁止 warm 和容差模式。原版 `sme-p7` 仍支持 `--tol 1e-6` 及复用。专用入口 `cfd_bsr_arm_k3_once` 按已验证的层依赖顺序处理一个右端项，内部消耗并释放工作区。按每个进程从 Prepare 到三轮解反置换结束的连续时间取中位数。独立 sweep 不再插入两者之间。计时后检查原始 FP64 残差及相对标量 K=3 的解误差。8B 把第一轮前扫并入 Prepare，判断优劣请用 `median_prepare_solve_s`。

[KP920 实测、分阶段口径和回退测试](results/kp920-p8-k3/report.md)

## Phase 8D 直接递推 K=3

在构建机运行 `./build_phase8.sh`。把生成的 `bin/probe`、`bin/sme-p7-once`、`bin/sme-p8{a,b}`、`bin/sme-p8d-{a,b,g}` 及对应的 `bin/test-sme-*`、`run.py` 和数据放在真机同一目录树。`--phase8d` 与 `--phase8` 独立选择，固定为冷启动三轮，独立校验在计时后。建议正式轮数为 12 的倍数，以平衡六组的运行顺序。

```bash
set -e
for b in bin/test-sme-p8d-{a,b,g}; do taskset -c 0 "$b"; done
for n in 4338 112777; do
    python3 run.py data/$n.cfd5bsr --assembled data/$n.raw.bsr \
        --phase8d --fixed-sweeps 3 --core 0 --repeats 12 > "$n.json"
done
```

8D-A 在第一次前扫计算并保留缩放后的 RHS。8D-B 融合预变换和第一次前扫。8D-G 在预变换中生成缩放后的 RHS，三次前扫均在 Solve 执行。直接调用一次性接口时，RHS 和输出 x 需使用互不重叠的缓冲区。A、B 路径会暂借输出存放缩放后的 RHS。G 路径复用已消费的逆矩阵空间。

[真机消融和交替复测](results/kp920-p8d-k3/report.md)

### Phase 9 Prepare 三项消融

`./build_phase8.sh --phase9` 为 8B 和 8D-G 分别生成八种组合及预取距离对照。掩码低三位依次为 9A1 片内地址复用、9A2 跨 L/U 流水、9B1 合并 FP32 写回。保留无参数的旧构建和默认后端。使用 512 bit SVE/SME 和 FA64，按一次冷 Prepare 连续计时到三轮解写回。

将该目录下的 bin、run.py、results/kp920-p9-k3 及两套原始 data 输入放到真机 /home/zyy 下的同一个实验目录。以下命令使用 CPU 0，逐个新进程运行，输出到指定目录。

```bash
bash results/kp920-p9-k3/bench.sh results/kp920-p9-k3/native
bash results/kp920-p9-k3/confirm.sh results/kp920-p9-k3/native
```

主测始终包含所有组合，后续按各网格主测总耗时中位数选取最快的非基线版本独立复测。单独的预取实验固定 A1，仅改变同层 L 首边的预取距离。用 `python3 results/kp920-p9-k3/analyze.py` 对照已归档的 8D 输入摘要检查原始记录并生成统计。详见 [真机报告](results/kp920-p9-k3/report.md)。

### Phase 9B2 和 9C1

使用 `./build_phase8.sh --phase9-bc` 构建 14 个真机变体。8B 比较原版与 C1。8D-G 和上轮 A1+A2+B1 分别比较原版、B2a 收尾交错、B2b 第六列融合，每种均包含 C1 关闭和开启。两项 B2 调度互斥，C1 只用于一次性 FP32 上下文。保留原始快照输入、FP64 重试与完整校验。

在 KP920 的实验目录放入 bin、data、run.py 和 results/kp920-p9bc-k3 下的 Python 脚本。每轮用独立的新进程运行。复测后将 native 目录带回同一版本的仓库，在 block-lusgs-sme 下执行统计，核对 8D 输入摘要。

```bash
out=results/kp920-p9bc-k3/native
mkdir -p "$out"
sha256sum bin/* > "$out/final.sha256"
python3 results/kp920-p9bc-k3/bench.py "$out"
python3 results/kp920-p9bc-k3/increment.py "$out"
python3 results/kp920-p9bc-k3/analyze.py > results/kp920-p9bc-k3/summary.json
```

详细结果见 [9B2 与 9C1 真机消融](results/kp920-p9bc-k3/report.md)。

### Phase 9C2、9D1、9D2

用 `./build_phase8.sh --phase9-cd` 构建一次性 K=3 后端、生命周期回归和布局检查。实验以 `sme-p8d-g-a1-a2-b1-c1` 为共同对照。9C2 的 `-detect` 仅识别，`-c2-1/4/8` 使用不同最短段长。9D 的 `-index` 先建索引再做全网求逆，`-d1-512/1024/2048` 按批生产和消费逆块，`-d2-512/1024/2048` 再复用求解向量空间。C2 和 D 分别在 C1 上消融。

将 bin、data、run.py、results/kp920-p9bc-k3 下的 Python 文件和本轮脚本放入真机目录。仅在真机运行以下采样命令，按顺序执行。9D2 另有 256、384 行两档探索。核验前将采样目录复制回带有 8D 和 9BC 归档的仓库。

```bash
set -e
dir=results/kp920-p9cd-k3
out="$dir/native"
mkdir -p "$out"
: > "$out/c-tests.log"
: > "$out/d-tests.log"
sha256sum bin/{probe,sme-*,test-sme-*} > "$out/final.sha256"
sha256sum bin/check-* > "$out/check.sha256"
for test in bin/test-sme-*; do
    case "$test" in
        *-index|*-d[12]-*) taskset -c 0 "$test" >> "$out/d-tests.log" ;;
        *) taskset -c 0 "$test" >> "$out/c-tests.log" ;;
    esac
done
python3 "$dir/study.py" c "$out"
python3 "$dir/study.py" d "$out"
python3 "$dir/confirm.py" "$out"
python3 "$dir/study.py" short "$out"
python3 "$dir/validate.py" "$out"
python3 "$dir/summarize.py" > "$dir/summary.json"
```

[9C2、9D1、9D2 真机消融报告](results/kp920-p9cd-k3/report.md)

### Phase 10A、10B-L64、10C-64

`./build_phase8.sh --phase10` 构建 C1、两个延迟 L 的后端和 10A 诊断程序。加 `main` 或 `diag` 可只构建其中一组。额外运行 `./build_phase8.sh --phase10 trace` 生成逐半轮检查程序。仅正式后端进入 `run.py --phase10`。原默认后端保持不变。

在真机实验目录准备 bin、data、run.py、results/kp920-p9bc-k3/bench.py 和 results/kp920-p10-k3 下的脚本。用新目录保存每批记录，避免覆盖已归档数据。

```bash
set -eu
dir=results/kp920-p10-k3
out=native
mkdir -p "$out"
sha256sum bin/* > "$out/final.sha256"
python3 "$dir/study.py" "$out"
python3 "$dir/study.py" "$out" diag
{
    for b in bin/test-sme-p10-*; do taskset -c 0 "$b"; done
    for n in 4338 112777; do
        for b in bin/diag-trace-*; do
            echo "$b $n"
            taskset -c 0 "$b" "data/$n.cfd5bsr" --assembled-snapshot "data/$n.raw.bsr" --fixed-sweeps 3
        done
    done
} > "$out/trace.log" 2>&1
```

将 native 目录取回到 results/kp920-p10-k3 下后运行 `python3 results/kp920-p10-k3/analyze.py`。快速验证可用 `python3 run.py data/4338.cfd5bsr --assembled data/4338.raw.bsr --phase10 --core 0 --repeats 6`。详见 [Phase 10 真机消融报告](results/kp920-p10-k3/report.md)。

### Phase 11 工作区和固定拓扑复用

[真机消融报告](results/kp920-p11-reuse/report.md)比较同一个 9C1 内核的四种生命周期。每次调用都重新求逆、更新全部矩阵块和右端项、固定执行三轮前后扫。保留原有 `cfd_bsr_arm_k3_once` 冷启动入口以及独立的容差求解入口。

| 基准选项 | 创建参数 | 跨调用保留的状态 |
|---|---|---|
| cold | CFD_K3_REUSE_NONE | 每次重新分配并重建 |
| pool | CFD_K3_REUSE_POOL | 工作区及临时缓冲，重新排序建索引 |
| sym-check | CFD_K3_REUSE_SYM_CHECK | 工作区与符号布局，逐次核对所有结构数组 |
| sym-fixed | CFD_K3_REUSE_SYM_FIXED | 工作区与符号布局，由调用方维护拓扑版本 |

示例使用 [cfd_bsr_arm.h](src/cfd_bsr_arm.h) 中的接口，编译参数见 `build_phase8.sh --phase11`。每个工作线程持有一个池。输入为已验证的 BSR。右端项与输出数组必须互不重叠。

```c
CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create(CFD_K3_REUSE_SYM_CHECK);
if (!pool) return 1;
for (size_t t = 0; t < steps; ++t) {
    CfdBsrFactorReport factor;
    CfdBsrSolveReport solve;
    CfdBsrK3PoolStats stats;
    CfdBsrStatus rc = cfd_bsr_arm_k3_pool_solve(
        pool, &matrices[t], rhs[t], x[t], 0, &factor, &solve, &stats);
    if (rc != CFD_BSR_CONVERGED) {
        cfd_bsr_arm_k3_pool_free(pool);
        return 1;
    }
}
cfd_bsr_arm_k3_pool_free(pool);
```

`sym-fixed` 的第 5 个实参必须与拓扑版本同步。若层边界、行指针、列号、对角或非对角槽映射有任何变化，更新版本号或先调用 `cfd_bsr_arm_k3_pool_invalidate(pool)`。仅变更矩阵数值及右端项时可保持版本号。无法保证版本更新时请使用 `sym-check`。池持有容量直到释放，失效操作允许保留已申请的工作区。

在构建机执行 `BIN_DIR=bin ./build_phase8.sh --phase11`。将生成的 bin、两套输入 data、results/kp920-p11-reuse 下的 Python 脚本和 results/kp920-p8d-k3/native 下两份输入指纹记录放到真机的独立实验目录，在该目录运行以下命令。使用新目录可以保留已有结果。

```bash
set -eu
d=results/kp920-p11-reuse
mkdir "$d/native"
(cd bin && sha256sum probe sme-p8d-g-a1-a2-b1-c1 test-k3-pool test-sme-p8d-g-a1-a2-b1-c1 bench-k3-pool) > "$d/native/final.sha256"
LC_ALL=C lscpu > "$d/native/cpu.txt"
python3 "$d/study.py" "$d/native" --verify-only
python3 "$d/study.py" "$d/native"
python3 "$d/analyze.py"
```

快速运行单个配置可用 `taskset -c 0 bin/bench-k3-pool data/4338.cfd5bsr --assembled-snapshot data/4338.raw.bsr --mode sym-check --steps 11 --mutate`。脚本限定 CPU 0、SVE/SME 512 位，并使用标量 K=3 与冷启动 9C1 做双重校验。计时不含外部数据生成、校验、缓存扰动与销毁。

### Phase 12A / 12B · K=3 固定拓扑调度

用 `BIN_DIR=bin-p12 bash build_phase8.sh --phase12` 构建。原池构造函数保留 Phase 11 行为。使用新构造函数可以逐池启用调度，无需设置全局环境变量。仅限 `sym-check` 和 `sym-fixed`。所有结构和拓扑版本约束同上。

```c
CfdBsrArmK3Pool *pool = cfd_bsr_arm_k3_pool_create_scheduled(
    CFD_K3_REUSE_SYM_FIXED, CFD_K3_SVE_TAIL | CFD_K3_PUBLISH);
```

上述组合对应 12A。可按位加入 `CFD_K3_EARLY_LOAD` 或 `CFD_K3_LATE_STORE`，分别对应 12B1 和 12B2，两项都加为 12B3。新接口的调用方和求解器使用相同的 `-DCFD_P12=1` 及 9C1 编译选项。数值刷新只在命中符号布局时使用 SVE 尾块内核。首次调用或拓扑重建仍在建表时处理尾块。后扫融合写回与变换调度从首次调用就生效。FP64 重试和独立容差模式继续使用原始路径。

```bash
taskset -c 0 bin-p12/test-p12-layout
taskset -c 0 bin-p12/test-k3-pool
taskset -c 0 bin-p12/bench-k3-pool data/112777.cfd5bsr \
  --assembled-snapshot data/112777.raw.bsr --mode sym-fixed \
  --steps 11 --mutate --schedule 12a
```

`--schedule` 可选 `p11`、`tail`、`publish`、`12a`、`12b1`、`12b2`、`12b3`。全批次的测量口径和复现方法见 [KP920 真机消融](results/kp920-p12-ab/report.md)。

### Phase 12C / 12D · K=3 邻居预取与对角求逆

用 `BIN_DIR=bin-p12cd bash build_phase8.sh --phase12-cd` 构建。计时和拓扑约束同 12A。调用方和求解器均开启 `-DCFD_P12=1 -DCFD_P12_CD=1`。旧版构建、原池构造函数和命令行默认调度保持不变。

| 基于 12A 的调度 | 新增标志 | 用途 |
|---|---|---|
| `12c1`、`12c2`、`12c4` | `CFD_K3_FAR_1`、`_2`、`_4` 三选一 | 在同一层内提前 1、2、4 个 SELL-4 切片预取远邻 |
| `12v2` | `CFD_K3_V2_CONTROL` | 小网格强制走原始 gather v2，作为对照 |
| `12d1` | `CFD_K3_D_OFFSET` | 根据符号布局计算对角块相对字节偏移，提前 16 行 |
| `12d8`、`12d24` | 在 12D1 上选 `CFD_K3_D_8` 或 `CFD_K3_D_24` | 对角块读预取提前 8 或 24 行 |
| `12d3` | 在 12D1 上加 `CFD_K3_STAGGER` | 将逆矩阵写回穿插到回代中 |
| `12cd` | 12D3 加 `CFD_K3_FAR_2` | 组合调度 |

`--phase12-cd-load` 构建另外开启 `-DCFD_P12_LOAD=1`，支持 `12d3l` 和 `12cdl`，分别在 `12d3` 和 `12cd` 上加 `CFD_K3_EARLY_NEIGHBORS`。提前加载只在同层下一组完整、且其首切片度数为 3 时触发。

```bash
taskset -c 0 bin-p12cd/bench-k3-pool data/112777.cfd5bsr \
  --assembled-snapshot data/112777.raw.bsr --mode sym-fixed \
  --steps 11 --mutate --schedule 12cd
```

矩阵数值和基址可逐步更换。行指针、列号、层或任何槽位映射变动时，`sym-fixed` 调用方必须更新 epoch 或显式使缓存失效。无法保证时使用 `sym-check`。计时、对照和复现步骤见 [12C / 12D 真机报告](results/kp920-p12-cd/report.md)。

### Phase 18 / 19 混合精度 K=3 真机消融

使用 `BIN_DIR=bin/p18 bash build_phase8.sh --phase18` 构建独立实验程序，包含冻结对照、成对 SVE、FP32 SME 变换、三单元同列打包及共享广播。现有默认后端和收敛模式不变。混合精度实验支持 `--mode sym-fixed` 或 `--mode sym-check`，指定 `--schedule 16r1 --p17 10066`。请注意与冷启动 9C1 的逐位兼容要求不同。示例在 KP920 真机实验目录下执行。

```bash
taskset -c 0 ./p18vm64 data/112777.cfd5bsr --assembled-snapshot data/112777.raw.bsr \
    --steps 11 --mode sym-fixed --mutate --schedule 16r1 --p17 10066
```

[真机结果](results/kp920-p1819/report.md) · [实验方法](results/kp920-p1819/method.md) · [逐版本表格](results/kp920-p1819/tables.md)
