---
name: coding
description: 编写 ARCS/PDK 工程代码时使用。当需要新增或修改应用逻辑、PDK 公共源码、ebus 消息、AT 命令、中间件模块、Kconfig/CMake 配置时触发。
---

# ARCS/PDK 编码原则

## 兼容约定

- 本技能同时适用于 Claude Code 和 Codex；不要依赖单一客户端专属工具名。
- 下文 `/xxx` 是触发示例；客户端不支持 slash 命令时，用对应自然语言请求即可。
- 需要用户选择或确认时，直接提出简短问题；如果当前环境提供专用提问工具，可使用该工具。
- 命令默认从仓库根目录执行；不要硬编码个人机器上的绝对路径。

## 修改范围优先级

1. 优先修改 `apps/` 下的应用工程，尽量在具体产品/app 内完成定制逻辑。
2. 只有当能力需要在多个 app 复用、或属于 PDK 公共框架能力时，才修改本仓库 `src/`。
3. 非必要不要修改 `arcs-sdk/`；如必须修改 SDK/HAL/驱动/RTOS 代码，先说明原因、影响范围和替代方案。

## 验证与实机开发

- 构建成功后，优先按项目 `AGENTS.md` 的板型对应关系使用 Lisem 验证目标功能，再进行实机烧录；使用当前构建的固件和独立测试实例。模拟器不支持的外设或行为记录为验证限制，并在实机补验。
- 进入实机烧录阶段时加载 `flash` skill。在目标设备进入 recovery / 串口烧录模式前，必须先在该设备 shell 执行 `kv set int user.disable_app_update 1`，再执行 `kv get int user.disable_app_update` 确认值为 `1`，防止云端应用 OTA 覆盖开发固件。
- 设备无可用 shell 时按 `flash` skill 的恢复流程处理，不得声称已关闭 OTA。烧录后必须告知开发者是否已关闭云端应用 OTA、回读结果以及设置仍然保留；恢复命令为 `kv set int user.disable_app_update 0`，未经用户要求不要自动恢复。
