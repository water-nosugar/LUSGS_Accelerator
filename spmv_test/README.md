# CFD 块 SpMV 单核真机实验

每个样本计算一个完整的 FP64 单右端项 y=Ax。输入取自 FASTSolver 第 10 步的 4,338 块行快照，28,848 个非零块。保持原始 BSR 行指针和块列号顺序，块内列主序紧密存储，按块列号间接读取 x，沿块行写出 y。x 取快照的 RHS，转换时比对原始和分层文件中的数值。

5×5 直接用 CFD 系数与向量，用谓词启用前 5 个 FP64 通道。8×8 采用相同块拓扑，对每个块按 A8[r,k]=A5[r%5,k%5]、x8[k]=x5[k%5] 扩展。全部 8 个分量参与运算。这是派生的硬件测试输入，物理方程的原始变量数是 5。

SVE 对每个块的列做广播 FMLA，沿一个输出向量累加。SME 每次调用进入一次流模式，使用 FMOPA，第 k 列谓词选通对应的 ZA 列，跨非零块累加 A[:,k]*x[k]，最后水平归约各行。5×5 使用 25 个 ZA 元素，8×8 使用 64 个。每条 FMOPA 同时选通一个输出列。实验覆盖全 tile 的有效部分和，未测矩阵单元的峰值利用率。

固定 CPU 0，输入驻留内存，固定 x，每组先预热各 20 次。正式计时 10,000 对完整 SpMV，相邻轮次对调 SVE/SME 先后顺序。CLOCK_MONOTONIC_RAW 包围一次内核调用，包含 SME 模式切换、矩阵和向量访问、归约和写回。读文件、打包、结果校验和写 CSV 在计时区外。运行前后都与基于原始块元素及 math.fsum 的参考乘积比对，要求相对 L2 误差 ≤1e-12。GFLOP/s 按 2 × 块数 × 块宽² / 单次耗时计算。

## 复现

本机运行 build.sh 生成静态 AArch64 程序。目标机在本目录运行以下命令。5.csv、8.csv 每行记录同一轮两个后端的纳秒数。

```bash
sha256sum -c input.sha256
python3 prepare.py 4338.raw.bsr 4338.cfd5bsr
taskset -c 0 ./bench bsr5.bin > 5.csv 2> 5.log
taskset -c 0 ./bench bsr8.bin > 8.csv 2> 8.log
python3 summarize.py > summary.json
```

## Phase 0 探针与 4+4 Tile SpMV

`sme_col5_pp8` 和 `sme_col8_pp8` 分别用两组四个 FP64 Tile。每组交错计算四行，另一组执行期间延迟当前组读回。组内行度数不等时逐行补剩余边，最后不足四行时走单行路径。CSV 同时包含两个原有 SME 核、普通 SVE、流式 SVE 和新的 `sme_col_pp8`，每轮轮换执行顺序。添加 `--check` 仅运行数值校验。

`bash fmopa/build.sh` 构建新探针 `fmopa/phase0_measure`。在 512-bit SVE/SVL 的 KP920 上以 `taskset -c 0 ./fmopa/phase0_measure > phase0-cycles.csv` 采样。使用每组 cycles `cycles/groups` 的中位数比较四组实验。

- FP64 单独 FMOPS、单独 Streaming SVE FMLS，以及 1:1 交错。混合组含两类指令各 64 条，可将其时间与两个单独组的最大值和总和比较。
- 八块 5×5 热数据转置，比较直接 ZA 访存和 Z 寄存器加 MOVA。每组 40 次切片加载和 40 次切片写回。
- `FMAXV`、`FADDV`、`LD1RQD` 各自在普通模式与流模式的吞吐量，无 SME_FA64 时跳过流式组。
- FP32 FMOPS 单 Tile 依赖链、四 Tile 交错，以及一条 FMOPS 接一条有反馈依赖的 MOVA。无 SME_F32F32 时跳过。

探针验证输出值及转置矩阵，计数器停用或复用的样本直接报错。用 `--check` 可以核对指令结果，无需 PMU。
