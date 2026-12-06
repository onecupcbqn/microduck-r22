# 仓库约定（给协作者和 AI 代理）

- 回复、文档、提交说明和 PR 一律用中文。
- 改动走分支 + PR，不直接推 `main`。PR 按 `.github/pull_request_template.md` 填写。
- 仿真或回归通过不等于实板通过，PR 里要分开写。
- 涉及上板的操作先对照 `firmware/body_u11/docs/身体板安全操作规程.md`：
  - 带电不插拔。
  - J7.4（REF）不送电。
  - 先开身体板，再启动 `r22-body`。
  - 写 Flash 只擦应用页 `0x08000000–0x08002FFF`，`0x08003000` 起的启动记录不能动。
- 改舵机 ID 用 `tools/bus_debug/servoid.c` 的守护流程：
  - 先确认旧 ID 回复干净一致、新 ID 空闲。
  - 只写一次。
  - 写完双向核对：新 ID 有回复、旧 ID 没有回复。
- KiCad 工程整目录打开（库和模型用相对路径），不要单独挪动 `.kicad_pcb`。
- 制造 ZIP 修改后要更新同目录的 SHA256。
