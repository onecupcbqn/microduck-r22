# Microduck R22G 复刻

Microduck 双足机器鸭的自制复刻。原版是 Pollen Robotics 的 Microduck，用树莓派、Dynamixel 舵机和官方 HAT。本复刻做了三处替换：

- 主控换成**立创·泰山派**（RK3566，下文简称 TSPi）。
- 舵机换成**优必选 UBTECH** 总线舵机。
- 电路自己设计：**身体板 R22G（六层）**加上**扩展板（四层 V13 / 六层）**。

本仓库收录目前在做的全部工程资料：PCB 原生工程与打样包、身体板 U11（STM32C011）固件、泰山派主机服务、仿真验证报告和上板调试记录。

> 详细总结见 [docs/项目总结.md](docs/项目总结.md)，当前进度与待办见 [docs/当前状态与待办.md](docs/当前状态与待办.md)。
> **动手之前必读** [身体板安全操作规程](firmware/body_u11/docs/身体板安全操作规程.md)。

## 系统组成

```
 电池 7.4–8.4 V
     │
 ┌───┴────────────── 身体板 R22G（6 层，59.5×38.5 mm）──────────────┐
 │ U11 STM32C011F4：按键/开关机联动、升压调压(TPS61288)、ADC(电池/舵机轨/电流/温度) │
 │ U12 BMI088 六轴 IMU；J2/J3/J4 舵机口（1 GND / 2 PWR / 3 DATA）               │
 │ 共享单线 BUS（1 Mbps 半双工，3.3 V 电平）                                      │
 └───┬──────────────────────────────────────────────────────────────┘
     │ J4：GND + DATA
 ┌───┴── 扩展板（4 层 V13）──┐        ┌──── UBTECH 舵机 ID14 / ID15 …
 │ 半双工收发、风扇、WS2812B、│        │
 │ ToF、照明、40 针接泰山派   │        │
 └───┬──────────────────────┘        │
     │ UART3 M1 (/dev/ttyS3) + OE(GPIO3 line1)
 泰山派 RK3566（Linux）：r22-body 守护进程独占 BUS，动作/传感器/关机握手
```

## 目录

| 路径 | 内容 |
|---|---|
| [`hardware/fab_20261109_body6L_ext6L/`](hardware/fab_20261109_body6L_ext6L/) | 2026-11-09 两块独立板打样包：身体板 R22G 与六层扩展板的 Gerber ZIP、BOM、KiCad 原生工程（`04原生工程/身体板/body_R22G.kicad_pro`）、DRC 与网表证据 |
| [`hardware/ext4L_V13_20261111/`](hardware/ext4L_V13_20261111/) | 2026-11-11 四层扩展板 V13：打板 ZIP、KiCad 10 原生工程、装配资料、3D 预览 |
| [`firmware/body_u11/`](firmware/body_u11/) | 身体板 U11 固件（`core/`、`src/`、`include/`）、构建脚本 `build.py`、回归测试、调试记录 `bench_records/` |
| [`firmware/body_u11/host/lifecycle/`](firmware/body_u11/host/lifecycle/) | 泰山派端 `r22-body` 守护进程（C，静态 AArch64）、`r22-bodyctl`、systemd 单元与安装脚本 |
| [`firmware/body_u11/host/`](firmware/body_u11/host/) | 其他主机端 Python：传感器接收、电压读回、实时姿态监视器 |
| [`validation/`](validation/) | 双板仿真验证：需求覆盖矩阵、首轮结果、IMU/电量专项、硬件风险判定、网表与日志 |
| [`tools/bus_debug/`](tools/bus_debug/) | 上板时用的 BUS/舵机调试小工具（舵机识别、扫描、读位置、**守护式改 ID**） |

大体积的仿真产物（assurance_r3 等约 800 MB）和历史迭代目录没有放进来，原件在 PHXARM 主机和 QNAP `ALL IN ONE PCB`。

## 构建

- **U11 固件**：ARM GNU 13.2.1 + Python 3。在 `firmware/body_u11/` 运行 `python3 build.py --mcu C011F4` 构建应用；本机标定的联动版用 `python3 commissioning/build_lifecycle.py`。烧录与地址核对见 [首板操作](firmware/body_u11/docs/首板操作.md)。
- **泰山派服务**：在 `firmware/body_u11/host/lifecycle/` 执行 `./build.sh test`，得到静态 `build/r22-body`；上机按该目录 README 运行 `preflight.sh` / `install.sh`。
- **舵机调试工具**：在 `host/lifecycle` 目录下运行 `aarch64-linux-gnu-gcc -O2 -static -I. -o servoid ../../../../tools/bus_debug/servoid.c transport.c`。

## 协作方式

- 改动走分支 + Pull Request，PR 描述按 [模板](.github/pull_request_template.md) 写清楚影响范围和验证方式。
- 涉及上板（烧录、上电、接线）的改动必须在 PR 里写明是否已实板验证，不能把仿真通过写成实板通过。
- 文档和提交说明使用中文。
