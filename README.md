# CFD-LUSGS Accelerator

本仓库是在 gem5 v25.1.0.0 基础上实现的 CFD 5×5 block LU-SGS
体系结构研究项目。项目入口、构建方法和实验管理见
[`projects/cfd_dsa/README.md`](projects/cfd_dsa/README.md)，文档索引见
[`projects/cfd_dsa/docs/README.md`](projects/cfd_dsa/docs/README.md)，历史方案标签见
[`projects/cfd_dsa/docs/history/GIT_SCHEME_TAGS.md`](projects/cfd_dsa/docs/history/GIT_SCHEME_TAGS.md)。

## 当前项目进度与主线方案（2026-12-01）

主线已完成从单线静态缓存（V30–V36）到**全冷轮（K=1）+ 大网格流式打包溢出 + 面向鲲鹏 950 同频 SME/SVE 系统协同**的完整演进与修正复验（已移除 U55C FPGA 专用路径与独立 Dot5 融合核，全部计算统一收归 8×8 定制 2D SME 阵列与 `fbr1` 树形递推）：

- **主线文档与最新数据**
  - [KP950 SME 主报告（L0–L5、数值口径、硬件边界与复现）](projects/cfd_dsa/docs/CFD_DSA_KP950_SME.md)
  - [KP950 P1/P2 实测报告（队列调度、SVE 组装、256 点 Tile 双缓冲与 Dot5 成对对照）](projects/cfd_dsa/docs/CFD_DSA_KP950_P1_P2.md)
  - [大网格流式打包溢出与多轮闭环（65K/131K）](projects/cfd_dsa/docs/CFD_DSA_GRID_PHASE12_20261130.md)
  - [单线全冷轮瓶颈分析（11/27）](projects/cfd_dsa/docs/CFD_DSA_SINGLE_LINE_ALL_COLD_20261127.md) · [分段溢出第 4 步消融（12K）](projects/cfd_dsa/docs/CFD_DSA_SINGLE_LINE_STEP4_20261127.md)
  - [V36 2D 行分段与混合打包验收基线](projects/cfd_dsa/docs/CFD_DSA_SME_V36_VERIFIED_20261124.md)
  - [KP950 修正重测完整摘要 JSON](results/cfd_dsa/analysis/kp950-sme/corrected-summary.json)
- **核心验证结果（2.5 GHz / 双 DDR5-6400 子通道 / 512 KiB SPM / 后置快照连续计时）**
  - **4K 整线（8 MiB L3，P2 SVE）**：控制器求解 `46.78` 拍/点、求解 ROI `46.88` 拍/点、整轮 `300.72` 拍/点（相对同配置 `L0-SVE` 求解快 `9.26×`，整轮快 `2.12×`）。
  - **256 点 Tile 双缓冲 + P2 SVE**：4K（无 L3）/ 16K（4 MiB L3）/ 64K（4 MiB L3）整轮分别为 `254.39` / `225.63` / `357.52` 拍/点，三组规模前扫系数 DDR 读均为 `0 B/点`。
  - **大网格高溢出与闭环收敛**：131,072 点（92.6% 溢出）后扫 `data_wait = 0`；4K/16K 动态非线性闭环均在第 8 轮收敛至相对外残差约 `5.05e-11`。
  - **回归与 RTL 验证**：112 组 KP950 复测独立复验通过，559 项项目单元测试全部通过，S=2 与 S=3 RTL 选择器（含回写避让）分别通过 2,048 组 Verilator 候选测试。

## gem5 Simulator

This is the repository for the gem5 simulator. It contains the full source code
for the simulator and all tests and regressions.

The gem5 simulator is a modular platform for computer-system architecture
research, encompassing system-level architecture as well as processor
microarchitecture. It is primarily used to evaluate new hardware designs,
system software changes, and compile-time and run-time system optimizations.

The main website can be found at <http://www.gem5.org>.

## Testing status

**Note**: These regard tests run on the develop branch of gem5:
<https://github.com/gem5/gem5/tree/develop>.

[![Daily Tests](https://github.com/gem5/gem5/actions/workflows/daily-tests.yaml/badge.svg?branch=develop)](https://github.com/gem5/gem5/actions/workflows/daily-tests.yaml)
[![Weekly Tests](https://github.com/gem5/gem5/actions/workflows/weekly-tests.yaml/badge.svg?branch=develop)](https://github.com/gem5/gem5/actions/workflows/weekly-tests.yaml)
[![Compiler Tests](https://github.com/gem5/gem5/actions/workflows/compiler-tests.yaml/badge.svg?branch=develop)](https://github.com/gem5/gem5/actions/workflows/compiler-tests.yaml)

## Getting started

A good starting point is <http://www.gem5.org/about>, and for
more information about building the simulator and getting started
please see <http://www.gem5.org/documentation> and
<http://www.gem5.org/documentation/learning_gem5/introduction>.

## Building gem5

To build gem5, you will need the following software: g++ or clang,
Python (gem5 links in the Python interpreter), SCons, zlib, m4, and lastly
protobuf if you want trace capture and playback support. Please see
<http://www.gem5.org/documentation/general_docs/building> for more details
concerning the minimum versions of these tools.

Once you have all dependencies resolved, execute
`scons build/ALL/gem5.opt` to build an optimized version of the gem5 binary
(`gem5.opt`) containing all gem5 ISAs. If you only wish to compile gem5 to
include a single ISA, you can replace `ALL` with the name of the ISA. Valid
options include `ARM`, `NULL`, `MIPS`, `POWER`, `RISCV`, `SPARC`, and `X86`
The complete list of options can be found in the build_opts directory.

See https://www.gem5.org/documentation/general_docs/building for more
information on building gem5.

## The Source Tree

The main source tree includes these subdirectories:

* build_opts: pre-made default configurations for gem5
* build_tools: tools used internally by gem5's build process.
* configs: example simulation configuration scripts
* ext: less-common external packages needed to build gem5
* include: include files for use in other programs
* site_scons: modular components of the build system
* src: source code of the gem5 simulator. The C++ source, Python wrappers, and Python standard library are found in this directory.
* system: source for some optional system software for simulated systems
* tests: regression tests
* util: useful utility programs and files

## gem5 Resources

To run full-system simulations, you may need compiled system firmware, kernel
binaries and one or more disk images, depending on gem5's configuration and
what type of workload you're trying to run. Many of these resources can be
obtained from <https://resources.gem5.org>.

More information on gem5 Resources can be found at
<https://www.gem5.org/documentation/general_docs/gem5_resources/>.

## Getting Help, Reporting bugs, and Requesting Features

We provide a variety of channels for users and developers to get help, report
bugs, requests features, or engage in community discussions. Below
are a few of the most common we recommend using.

* **GitHub Discussions**: A GitHub Discussions page. This can be used to start
discussions or ask questions. Available at
<https://github.com/orgs/gem5/discussions>.
* **GitHub Issues**: A GitHub Issues page for reporting bugs or requesting
features. Available at <https://github.com/gem5/gem5/issues>.
* **Jira Issue Tracker**: A Jira Issue Tracker for reporting bugs or requesting
features. Available at <https://gem5.atlassian.net/>.
* **Slack**: A Slack server with a variety of channels for the gem5 community
to engage in a variety of discussions. Please visit
<https://www.gem5.org/join-slack> to join.
* **gem5-users@gem5.org**: A mailing list for users of gem5 to ask questions
or start discussions. To join the mailing list please visit
<https://www.gem5.org/mailing_lists>.
* **gem5-dev@gem5.org**: A mailing list for developers of gem5 to ask questions
or start discussions. To join the mailing list please visit
<https://www.gem5.org/mailing_lists>.

## Contributing to gem5

We hope you enjoy using gem5. When appropriate we advise sharing your
contributions to the project. <https://www.gem5.org/contributing> can help you
get started. Additional information can be found in the CONTRIBUTING.md file.
