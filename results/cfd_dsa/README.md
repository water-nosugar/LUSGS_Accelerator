# CFD-DSA 当前结果

2026-11-09 清理了第 40 轮之前的冗余轨迹、历史构建副本和 Python 缓存，共释放约 44 GiB。

| 目录 | 保留内容 |
|---|---|
| `current/` | 65/1024/4096 点基线与广播对照的完整结果链接 |
| `datasets/` | 冻结输入及来源信息 |
| `baselines/` | 原有回归基线 |
| `campaigns/` | 当前入口、5/5/1 参考和第 40 轮起保留原始证据。受清理影响的旧实验保留配置、统计、摘要或验收记录 |
| `analysis/` | 结论、分析代码、源码信息和当前实验 |
| `maintenance/cleanup-20261030.json` | 本次删除量与保留范围（小型清单） |

KP950 的 2026-12-01 修正重测使用后置快照计时，逐例关联模拟器、客体和参考程序的指纹。[复测摘要](analysis/kp950-sme/corrected-summary.json) 与 [实验口径](../../projects/cfd_dsa/docs/CFD_DSA_KP950_SME.md)。

旧报告中的“原始轨迹完整保留”“可恢复归档”是当时的状态，现在不再成立。被删除的旧轨迹不能继续做离线重放；需要时按保存的配置重新运行。保留的验收 JSON 是历史记录，不代表本次重新验收。

当前采用方案见 [CURRENT_SELECTION.json](analysis/accelerator-goal-20261103/CURRENT_SELECTION.json)。冻结输入见 [datasets/current](datasets/current/)。
