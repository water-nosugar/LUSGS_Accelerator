# 在 Arm 服务器上验证 5×5 FP64 Block LU-SGS

## 实验边界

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

主指标为同输入、同核的 `median_prepare_solve_s`，即每次的打包及分解耗时加完整迭代求解耗时，再取中位数。求解前有一次独立扫掠校验，因此这项测量包含预热效果。用标量中位数除以 SME 中位数计算求解加速比。另看每次进程的 `wall_s`，其中包含文件读取、校验和进程开销。用 `phase_ns` 分析 sweep、update、residual、norm。对照两个 SME 版本时须同时考虑新对角块打包和三次遍历的代价。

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
python3 block-lusgs-sme/run_phase5_gem5.py --bin-dir block-lusgs-sme/bin \
  --output work/phase5-gem5-atomic --cpu atomic --datasets 4338 112777
```

真机与 gem5 使用相同的求解算法和输入。gem5 在 Prepare、独立 Sweep、Solve 分别记录 ROI，端到端时间取 Prepare 与 Solve 之和。`o3` 使用 `kp920-72f8-aligned` 的乱序模型。`atomic` 复用该配置的时钟与缓存配置并计入原子访存延迟，适合大网格功能与方向性比较。SME 指令发射、并行访存和绝对延迟仍以真机和 O3 数据为准。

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
  --output work/b2-svl-regression --cpu atomic --datasets 4338 \
  --backends sme-p3-s3 sme-p3-s4 sme-p5-s6 --sme-svl-bits 1024
```
