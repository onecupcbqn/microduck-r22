# R22G 最低设定单次升压试验

本试验只用于这块已核对 UID 的 R22G。程序在 U11 的 SRAM 临时运行。试验期间，原应用的按键、BUS 和姿态采样会暂停。系统复位后回到原 Flash 应用。主机工具会检查原应用及下载镜像的 SHA-256。

## 首次接线

按 [B5 装配检查](../../../../assembly_guide_v2_20261116/content_v2.py) 核对装配和关断路径。输入保持约 7 V。断电接线时，隔离泰山派宽压供电和 BUS，拔下两个舵机。连接限流电源和已知假负载。示例轻载为 220 Ω、额定至少 1 W，在 8.17 V 约为 37 mA。电流限制要结合实际静态消耗、试验负载和启动瞬态设置。

## 准备与执行

在 body_firmware 目录运行以下命令。编译和仿真可以在具备 ARM GCC 和 Unicorn 的电脑上执行。实板命令在安装了项目 ST-LINK 工具的 Windows 电脑上运行。

1. 执行 `python commissioning/first_boost/build.py`，记录输出摘要和生成的 first_boost.bin 路径。用 `python tests/test_first_boost_ram.py <bin路径>` 验证该镜像。
2. 执行 `python commissioning/boost_pulse_swd.py prepare <bin路径> <SHA256>`。返回 READY 后，PA5 固定高，PA7 保持低。记录这次返回的 launch_nonce。用示波器地夹接 TP1，核对 TP5 已稳定在约 3.3 V。此时读到的两路电压属于使能关闭时的基线。
3. 固定探头到 TP3 对 TP1，选 DC 耦合、2 V/格、约 2 ms/格、上升沿单次捕获。触发电平介于当次稳定电压和预期最低升压值之间。例如基线 7.08 V 时可设 7.6 V。记录限流值、负载、TP5 实测电压并让示波器进入等待触发。
4. 准备就绪后，执行 `python commissioning/boost_pulse_swd.py pulse <同一bin路径> <同一SHA256> <本次launch_nonce>`。程序先验证启动编号和新 ADC 样本，再握手启动一次。PA5 固定为最低指令，PA7 的使能窗口由 TIM17 单脉冲限制为 8 ms。故障可提前关断。保留终端结果和示波器截图。插入探头或启动限流造成的扰动需要在解释结果时注明。
5. 主机在这次尝试后恢复并核验 Flash 应用的采样与 PA7 低电平。准备阶段要提前退出时，可运行 `python commissioning/boost_pulse_swd.py restore`。准备等待超时或测试完成后无人读取，运行中的诊断固件也会关断并发起系统复位。USB 中断且无法核对结果时，先按已执行处理，恢复后读取状态；重新上电会从原 Flash 启动。

TP3 是舵机总电源。ADC 模拟滤波有约 2.4 ms 的时间常数，实际尖峰以示波器波形为准。8 ms 的一次脉冲只用于观察能否开始升压及撤销使能后的响应。闭环稳压、整机运动、9.3 V 持续运行均需要另行验证。

## 在 J2 观察一次 9.00 V 输出

万用表用直流电压档，黑笔接身体板 J2-1，红笔接 J2-2；J2-3 是 DATA。U11 读取的 TP3 位于支路保护元件之前，J2 的电压由万用表独立记录。上电前固定表笔，从最低输出测试到 9 V 测试保持接线和供电一致。

如果沿用只有电压旋钮的适配器，可以在电源输出已核对为约 7.4 V 的条件下，给正极串接一只 10 Ω、至少 10 W 并可按该功率散热的电阻，再接身体板 BAT+。负极直达 BAT−。在空闲舵机口的 2、1 脚之间接 1 kΩ、至少 ¼ W 的电阻，另一端口留给万用表。硬短路时该串联电阻把适配器提供的电流限制在约 0.74 A，耗散约 5.5 W；板上电容仍能释放已储能量。9 V 时输出电阻耗散约 0.081 W。若启动时 TP2 因串联压降而触发欠压，记录本次中止结果并关电。

1. 在上文最低档试验的 `pulse` 命令后添加 `--result minimum.json`，保留这块板实际产生的结果，并用示波器核对启动波形。
2. 在 body_firmware 目录用 `python commissioning/first_boost/build.py --nine-volt` 构建独立的九伏镜像。对新镜像执行 `python tests/test_nine_volt_ram.py <9V镜像路径>`。使用输出目录中的 nine_volt.bin 和对应 SHA-256。
3. 用 `python commissioning/boost_pulse_swd.py prepare <9V镜像路径> <SHA256> --nine-volt` 装载到 RAM，记录本次启动返回的 launch_nonce。
4. 万用表就位后，执行 `python commissioning/boost_pulse_swd.py pulse <9V镜像路径> <SHA256> <launch_nonce> --nine-volt --minimum-result minimum.json --result nine-volt.json`。记录 J2 实测值。控制器从最低命令起步，根据 ADC 调整 PWM。硬件使能窗口最长 5 秒。通过的结果须在关断前连续至少 2 秒读到 8.92–9.08 V，并回读到使能为低。主机随后核验原应用恢复运行。

[STM32C011 数据表，表 13 的 PA7 复用](https://www.st.com/resource/en/datasheet/stm32c011f4.pdf) · [TPS61288 数据表](https://www.ti.com/lit/ds/symlink/tps61288.pdf)
