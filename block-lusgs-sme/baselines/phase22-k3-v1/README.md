# Phase 22 · 固定三轮软件基线 v1

冻结标识为 `phase22-k3-v1`，入选程序为 **`b2-d1a-d2b`**。后续 Block LU-SGS 软件与加速器比较以这版固定拓扑复用步为参照。历史日志中的 `frozen` 特指 Phase 18 的 `p18vm64`。两者不能混用。

| KP920 单核 | Prepare | Solve 三轮 | 复用步 | P95 | 首步 | 11 步均摊 |
|---|---:|---:|---:|---:|---:|---:|
| 112,777 单元 | 19.577 | 14.990 | **34.567** | 34.952 | 54.768 | 36.926 |
| 4,338 单元 | 0.783 | 0.525 | **1.312** | 1.433 | 2.522 | 1.442 |

单位 ms。每版两批各 8 个独立进程，进程内先取 10 个复用步的中位数，再跨 16 个进程取中位数。11 步均摊含首次建表，该指标在大网格上由 `b2-d2b` 取得最低值 36.438 ms。主指标仍取长期固定拓扑复用步。

## 实验合同

- KP920 CPU 0，单线程、单 RHS、零初值，SVE / SME 向量宽度均为 512 位。原始 FP64 BSR 和 RHS 已就绪。每步重算 FP64 逆、SME 预变换及缩放 RHS，FP32 系数与成对 SVE 扫掠，发布原序 FP64 解。工作区及拓扑可复用。
- 计时覆盖一次数值 Prepare 和三次完整前后扫，包含必要置换、异常检测及重试。排除装配、读取文件和事后核验。固定三轮内不算残差、不判收敛。保留独立的 1e−6 模式，不与它混排。
- 复测参数固定为 `--steps 11 --mode sym-fixed --mutate --schedule 16r1 --p17 10066`。两组交替扰动输入。同一输入须可重复，对独立 FP64 三轮参考的相对解误差小于 1e−5，标准网格不应触发整步重试。时间不能作为数值验收阈值。

## 代码入口

| 路径 | 作用 |
|---|---|
| [构建脚本](../../build_phase22.sh) | 默认 B2 + D1a + D2b，单项开关和实验后端显式启用 |
| [基准程序](../../src/bench_k3_pool.c) | 两组扰动、计时、结果复现与标量参考 |
| [工作区与符号索引](../../src/cfd_bsr_sme_p11_pool.inc) | D1a 预解码 32 位源偏移、符号失效及整步回退 |
| [分片](../../src/cfd_bsr_sme_p16_tiles.inc) · [逆块访存](../../src/cfd_bsr_sme_p16_io.inc) · [T8](../../src/cfd_bsr_sme_p6_prep.S) | D2b 通过 ZA5 暂存下一批对角首行，保留主元检查 |
| [求解控制](../../src/cfd_bsr_sme_p18.inc) · [扫掠汇编](../../src/cfd_bsr_sme_p18.S) | B2 独立首扫与其余五次半扫 |
| [回归测试](../../src/test_bsr_k3_pool.c) | 跨片、指针切换、病态块、溢出恢复、tol 等 |
| [源文件清单](sources.list) · [真机哈希](native.sha256) | 仅列本阶段所需构建文件，记录正式与逐项消融程序、探针、数据的 SHA-256 |

## 复核与重建

在 `block-lusgs-sme` 或独立归档解压后的 `phase22-k3-v1` 根目录执行。只复核无需交叉编译器、真机或原始网格。重建使用记录在 [layout.txt](../../results/kp920-p22/layout.txt) 的工具链和静态运行库，使用临时空目录，不覆盖现有产物。工具链不同可能导致哈希不同。

```bash
bash baselines/phase22-k3-v1/check.sh
bash baselines/phase22-k3-v1/check.sh rebuild
# 单独构建入选程序到 bin/p22/b2-d1a-d2b
bash build_phase22.sh
```

冻结归档包含源码、真机静态程序、回归程序、性能日志、结果表和复核脚本。大网格输入单独保存。归档中 `native/` 是真机入口，`results/kp920-p22/native/` 是只读历史证据。在 KP920 的 zyy 独立目录里，让前者的 `data/` 指向匹配哈希的四个快照。按以下顺序复测，新建轮次目录，不会覆盖原始数据。

```bash
cd native
sha256sum -c native.sha256
sha256sum -c tests.sha256
bash run.sh repeat1 8 frozen ctrl b2-d1a-d2b b2-d2b
bash run.sh repeat2 8 b2-d2b b2-d1a-d2b ctrl frozen
bash run.sh remove-one 4 ctrl b2-d1a-d2b b2-d2b d1a-d2b b2-d1a
```

[实验报告](../../results/kp920-p22/report.md) · [正式两批汇总](../../results/kp920-p22/baseline.csv) · [逐项关闭](../../results/kp920-p22/ablation.csv) · [全量筛选和诊断](../../results/kp920-p22/results.csv) · [计数器与数值审计](../../results/kp920-p22/summary.json)

两份精简表的 delta_ms 等于本行减 reference，speedup 等于 reference 除以本行。正式表以旧版为参照，消融表以入选版为参照。全量表中 diagnostic=1 不参与选型。保留版本 v1 的清单和归档，后续改动用新版本名或新实验目录。
