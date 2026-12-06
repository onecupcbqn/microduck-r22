# R22G U11 应用更新 2026-12-05（ADC 标定版）

- 配置：R22G_本机.json（battery_adc 997661 ppm、servo_adc 1000726 ppm，offset 0；boost、STOP、FINAL 均未放行）
- 新应用：body_C011F4_LIFECYCLE.bin，11396 B，SHA-256 23db1d77…9535e7
- 写前备份：U11-before-16K.bin（SHA-256 1de59c69…cce9dd8，原应用 0b2a65f8…，启动记录 75 个槽位）；Windows 侧 backups\lifecycle-20261205-161758
- 过程：st-flash 两次整段写入均报 Flash programming error 0x80，应用区被部分写坏（write_20261205.log、write_retry1.log）；st-flash 按页写入第 2 页 3 次均失败（write_pages.log）。改用 SWD 直接操作 FLASH 寄存器逐页擦写，SWD 链路偶发失败，第 5 页第 4 次成功（write_manual3.log）。
- 结果：两次独立 16 KB 回读，应用区 0 字节差异，应用 SHA-256 与构建一致；0x08003000 起启动记录与写前完全相同。
- 写后 MCU 处于复位暂停，待物理断电冷启动后核对运行与采样。
- 冷启动核对（2026-12-05）：签名匹配新镜像，calibrated=1，boot=76（启动记录新增 1 条），IMU 与 ADC 采样持续更新，SYS 7.570 V、SERVO 7.194 V、VDDA 3.297 V，升压使能为低。

## 泰山派 eMMC 整盘备份与服务安装（2026-12-05）

- 备份位置（zjcpc）：`E:\tspi-backup\tspi-mmcblk0-20261205.img.gz`，分区表 `E:\tspi-backup\tspi-layout-20261205.txt`
- 压缩包 2304848842 B，gz SHA-256 `9239a39dbde7439c9ba5486ebc21dbcb2b2b7cd78c80181c0bc2c4220652dbeb`
- 解压全盘校验：15636365312 B（与 mmcblk0 一致），raw SHA-256 `31022f58aeeaf586c71f31edb31d3b74410d7d68dd0a23805fb068a08c2626dd`
- 方法：adb 分 30 段（每段 512 MiB，gzip -1），每段再切 16 MiB 小块逐块 `adb pull` 并校验 SHA-256。备份期间 USB 链路频繁中断（大文件 pull 停在 0–76%），小块重试后完成。
- 恢复：`gzip -dc tspi-mmcblk0-20261205.img.gz | dd of=/dev/<eMMC> bs=4M`（或用 Rockchip 工具烧录解压后的 img）。
- 备份后安装：`install.sh` RC=0，`systemctl enable --now r22-body.service` 运行中；身体板未开机时 `r22-bodyctl status` 全零（预期）。

## 上机联调：BUS 通信与 UV 启动误报修复（2026-12-05 晚）

- BUS 正确接法：身体板 J4.1 GND → 扩展板 J2.1；J4.3 NECK_DATA → J2.2；J4.2 NECK_PWR（舵机轨，经 F4）**不接**。扩展板 J2 只有 2 针，不能与 J4 直通对插。曾误把 NECK_PWR 插到 J2.2（DATA），身体板当时未上电，未见损伤。
- 扩展板未插稳时 UART3 无回波；插稳后 100 B 自环 100 B 收回。身体板未上电时 DATA 空闲约 0.3 V（偏置由身体板 U10/R37/D4 提供），属预期。
- 泰山派已 `systemctl mask poweroff.target`，身体板关机请求不会让泰山派关机。**FINAL 联动测试前需 unmask。**
- **固件缺陷**：`hub_init()` 在 body_init（IMU I2C）和 PWM/UART 初始化之前记录 UV 调度起点，开启电池 ADC 资格后首个 tick 超过 `PREFAB_UV_MAX_GAP_MS`(10 ms)，于约 11 ms 锁存 ADC_fault → 关机请求（状态帧 flags=0x13，requested_at=11）。修复：`src/runtime.c` 主循环前 `hub.protection.uv.last=board_ms();`（BODY_LIFECYCLE）。
- 新镜像 `uvfix/body_C011F4_LIFECYCLE.bin` 11416 B，SHA-256 `317be29577ac1f6c36cb5c75f32f500f99d4b16db9f8b67082eff2a8119a0cba`，协议签名不变。SWD 逐页写入一次成功，两次回读 0 差异，journal 不变；写前备份 `...\backups\lifecycle-20261205-161758\U11-before-uvfix-16K.bin`。
- 修复后 boot=99：pending=0，battery 8.096 V，servo 7.722 V，calibrated=1，IMU 有数据，无触碰稳定运行 > 7 min。此前"电源灯容易熄灭"疑为电池托板/接线接触，待观察。

## STOP 回复守卫与损坏事故（2026-12-05 夜 – 12-06）

- STOP 资格镜像：`stoptrial/`（400 µs，SHA-256 8809495d…428a）、`stopmeasure/`（4000 µs，fb2f7029…b86d）。`build_lifecycle.py` 限制 `300+(210+stop)*2+1870 < 11000`，6000 µs 被拒。
- 守卫修复候选 `stopfix400/` 11472 B，SHA-256 `c5a963d852f9eb8422e2b184726e05b249d38af3509ffeabf16f9242703f6175`：`board_tx_guard()`，本机原生帧发送完成后守卫 0 µs，避免舵机约 20 µs 的回复被自身 TX 守卫吃掉。已写入并 VERIFIED，**尚未上机验证**（板随后损坏）。舵机 ID14 有回复但数据错，ID15 无回复，仍待查。
- **事故**：调试期间泰山派单独由 USB 供电，`r22-body` 与探测程序持续驱动共享 BUS；身体板多次断电重启。BUS 高电平经 U8/U9 保护二极管倒灌 BODY_3V3（现象：断电时电源灯微亮），随后上电时出现板子发热、灯变暗，之后按键只闪一下即灭。
- 排查：J7.4(BODY_3V3)–J7.5(GND) 正反 11.3→9.7 Ω。3 V 注入：U12 BMI088 严重发热 → 拆除后 18.5 Ω；U11 STM32C011F4U6 发热 → 拆除后 3.37 kΩ（短路排除）。U12 约 20 Ω、U11 约 18.5 Ω 内部击穿。
- 修复计划：换新 STM32C011F4U6（UFQFPN-20），BMI088 可后补（固件对 IMU 缺失只记故障码并重试，不关机）。新芯片为空片，需整片写入：应用 + 0x08003000 启动记录（依旧 U11 备份 `U11-before-*.bin` 的设备身份处理，不得重置复用旧会话）。U8/U9 供电未短路，但 I/O 可能受损，换片后需复核 BUS 收发。
- **上电顺序规定**：先开身体板，再启动泰山派 `r22-body`；关机先停服务，再关身体板。身体板未上电时泰山派不得驱动 BUS。`r22-body` 开机自启待泰山派接回后关闭。硬件建议：BUS 侧增加串阻/隔离（如加大 R40/R45 或加 Ioff 型缓冲），防倒灌。
- **更正（2026-12-06）**：U8 TXU0101 与 U9 SN74LVC1G17 均有 Ioff，D4 阻断反向，BUS 倒灌仅微安级，不足以致损。损坏仅限 3.3 V 轨上 4.0 V 绝对最大值的 U11/U12，5.5 V 级器件完好，判为 BODY_3V3 短时过压（4–6 V）。候选来源：J7.4 误接 5 V、R37 位置连锡导致 BUS_5V 接入、测量搭接；尚未确认。详见 `docs/身体板安全操作规程.md`。
- 换片：新 U11 UID 710054001950455547383020，出厂 OPTR 0xfffffeaa，整片空白，写前读出 `U11new-…-initial-16K.bin`。写入 stopfix400 应用 + 启动记录头 base=1000（`e803000017fcffff396ec6d04d424f54`），两次回读 0 差异（`U11new-after-stopfix400-*.bin`）。SWD 清除 FLASH_ACR.EMPTY 后软复位运行：boot=1001，cal=1，bat 7.95 V，servo 7.59 V，VDDA 3.28 V，复位标志 0x1c000000。新 U12 I2C 读 ID 失败（body fault=5，i2c_errors 递增），待查。
- U12 补焊（原位热风 + 清洗）后：J7.4–J7.5 3.2 kΩ；I2C 0x19 ID 0x1E、0x68 ID 0x0F；body phase=3 fault=0 valid=1，约 100 样本/s，i2c_errors=0。平放 acc ≈ (0.02, 0.06, 1.00) g。90 s 动作测试（boot=1023 全程无重启）：倾斜时 acc 达 (0.13, −0.64, 0.76) g（模长 1.00 g），gyro X 峰值约 −313 °/s（按 ±2000 °/s 换算），按压/轻敲期间无 I2C 错误、无样本中断。U12 判为焊接合格。
- 待查：boot 由 1004 跳至 1023（期间约 19 次启动），需确认是否为人工开关机；若否，与"电源灯随机熄灭"一并排查（RST 线、电池接触、LTC2954）。
- 2026-12-06 BUS 复联：TSPi 收发计数等量增长（仅自身回波），身体板无回应，待查。TSPi 宽压线取自 J4.1/J4.2，开机后 TSPi 不亮；J4.1–J4.2 0 V，**F4（0467003.NR，0603 3 A 快熔）开路**，F2/F3 正常，J2.2/J3.2/J4.2 对地均为 kΩ 以上（无残留短路）。F4 熔断说明 NECK_PWR 曾有 >3 A 级短路/过流事件，时间未知，可能与 J4 线束拆分（7.7 V 与 DATA 同插头）有关；ID15 无回复与 F3 无关（F3 正常）。
- 2026-12-06 F4 原因追溯：用户回忆当天在泰山派插着 USB 的情况下热接了宽压线（以前冷接都能正常亮）。判断 F4 为热插冲击电流或接插瞬间短路熔断。规程已补充：宽压线只在身体板断电时接；USB 与宽压不同时接。泰山派 USB 路径之后仍正常（BUS 回波测试时在运行），宽压输入是否受损待 F4 换好后冷接验证。
- 2026-12-06 F4 换新后泰山派宽压冷接点亮。泰山派装天线后 Wi-Fi 自动连 `zjc`（172.26.17.177，autoconnect-priority 10）；zjcpc 侧 AmneziaVPN 会接管 172.26.17.0/24 并拦截局域网（WSAEACCES），测试期间需关闭或放行局域网。
- 2026-12-06 BUS 复测（无舵机）：SWD 监视显示 `r22-body` 启动前身体板 RX 为 0，启动后约 6.7 kB/s 持续接收，rx_overruns=0、uart_errors=0、USART 无 ORE/FE；主机 `r22-bodyctl status/sensors` 返回 boot=1026、fresh=1、bat 7965 mV、servo 7334 mV、calibrated=1、IMU acc≈(12,782,10868)。**BUS 双向通讯正常**，此前“只有回波”未再复现（推测与当时线束/供电状态有关）。boot 1025→1026 与用户换线开机一致，无异常重启。
- 2026-12-06 接入 ID14/ID15 后（boot 1027，断电接线）：`r22-bodyctl status` stop_acked=0，SWD 逐字读 lease：attempted=0b11、acked=0、status=2（MISSING_ACK），主机按设计封锁动作。块读 `read_memory` 返回陈旧缓冲，逐字读正常。
- 同日只读探测（停 `r22-body`，TSPi 直接发 IDENTIFY `fc cf id 01…` 与 READPOS `fa af id 03…`，各 3 轮，舵机不动）：自身回波均正确；**ID14 有回复但损坏**（期望 10 字节，收到 9–12 字节；帧头 `fa af 0e aa` 变成 `3d 38`/`3d fc`/`ff 38` 等，中段 `00 00 00` 和结尾 `ed` 常完好，像回复开头与总线换向重叠或边沿劣化）；**ID15 两种命令均零回复**。zjcpc 热点改为 2.4 GHz（SSID zjc），TSPi 地址 192.168.137.119。
- 同日 J2/J3 舵机互换后复测，结果不变（问题跟随舵机）。只读扫描 ID 1–40：**仅 ID14 有回复**。ID14 的损坏回复中混有 ID15 的固件特征字节（`33 18 … 04 24`），判断**两个舵机 ID 都是 14**，同时应答造成碰撞；ID15 不存在。待单舵机复测确认。
- 同日**单舵机确认 ID 冲突**：只接一颗时 ID14 IDENTIFY 连续 3 次干净一致（`fc cf 0e aa d3 18 11 01 b5 ed`，固件 d3 18 11 01 = 原记录的 14 号）。按用户要求用单次写入工具（先查 16 空闲，只写一次，再双向核对）改 **14→16，结果 OK**：16 回复同一固件，14 无回复；改 ID 应答帧 byte2 已是新 ID（`fa af 10 aa 00 0e …`）。注意：固件 STOP 名单与主机 identify/LIMITS 仍按 14=d3 18 11 01、15=33 18 04 24 写死，另一颗（应为 33 18 04 24）目前仍是 ID14。
- 同日接 B（ID14，固件 33 18 04 24）+ C（ID15，固件 33 18 04 24），只读扫描两颗均干净。此后一次开机（约 boot 1030）U11 对 SWD 和 BUS 均无响应约十余分钟，随后板子自动断电；重新开机为 boot 1033，复位标志 0x0c000000（上电+引脚），电池 7.94 V，故障码 0。按用户开关机次数推算多出约 2 次启动，原因未明（前次 1004→1023 同类）。已在 zjcpc 挂后台 SWD 监视（`E:\tspi-backup\r22_watch.py`，日志 `r22_watch.log`，3 h，记录启动号变化、复位标志、电池最小值、STOP 计数）。
- boot 1033 启动 `r22-body`：**stop_acked=1**，lease attempted=0b11、acked=0b11，身体板对 ID14/15 的原生 STOP 均收到确认（STOP 确认链路首次通过）。摆动仍会因主机 identify 表（14 应为 d3 18 11 01）拒绝，需把 A 改回 14 或改主机表。
- 同日 22:26 断电换舵机后，SWD 监视至 22:40:36 才见下一次启动（1033→1034，复位标志 0x0c000000），期间 U11 没有任何启动记录；用户报告“又自动关机”。说明这次是上电后 U11 根本没跑到启动记录写入、整板即断电，原因待查（候选：开机键/LTC2954 保持、电池接触、ST-LINK 线）。zjcpc 热点无客户端时会自动关闭，已设 `PeerlessTimeoutEnabled=0`。
- boot 1034 总线上为 ID14（33 18 04 24，即 B）+ ID16（A）。用单次写入工具依次改 **B 14→15、A 16→14**，均 OK。现配对：**ID14 = A（d3 18 11 01）、ID15 = B（33 18 04 24）**，与固件 STOP 名单及主机 identify 表一致。C 也是 ID15，不能与 B 同时上总线。
- 同日 boot 1034 摆动测试：手动 BEGIN 后 IDENTIFY 14/15 均 OK；单次 MOVE ID14 188→210 约 0.2 s 到位，过程中 POSITION 每 30 ms 读取全部成功，RELEASE OK（**舵机实动、读位置、卸力链路均通**）。但 `r22-bodyctl swing` 两次均约 1.7 s 后 `ERR position` 中止。SWD 读到：lease phase=6（FAULT）、status=5、faults=1，`board_diag.uart_errors=1`，hub `uart_fault=1`，电源状态 4（SHUTDOWN_OVERDUE），lease.rejected 持续增长。即**摆动中身体板 UART 出现一次帧/噪声错误 → `unload_uart_fault` 永久封锁应答 + `hub_uart_fault` 请求关机**，主机随即失去新鲜状态。疑与此前“U11 不应答→随后自动断电”同一机制（待证实）。下一步：示波器看舵机运动时 DATA/GND；评估单次 UART 错误即封锁+请求关机的策略。
