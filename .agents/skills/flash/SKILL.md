---
name: flash
description: 烧录 ARCS 固件到开发板时使用。用户提到 /flash、烧录、刷机、flash、下载固件到设备时触发。
---

# ARCS 固件烧录

## 约定

- 同时适用于 Claude Code 和 Codex；`/xxx` 是触发示例，客户端不支持 slash 命令时用自然语言即可。
- 默认在仓库根目录执行；不要硬编码个人机器路径。
- 烧录是写入操作，执行前先汇总将写入的文件、分区/地址和目标设备。
- 多设备连接时必须明确指定目标设备（ADB serial 或串口），不要猜目标设备。
- 失败时停止后续步骤，保留错误输出再排查。

## 使用方式

`/flash [app名称] [选项]`

## 烧录方式选择

| 场景 | 方式 | 说明 |
| --- | --- | --- |
| **默认（推荐）** | ADB 烧录 | 设备出厂不带串口，ADB 是主流方式；Linux 使用 `adb_download.sh`，Windows 使用 `adb_download.ps1` |
| **仅改 CP / 应用代码** | ADB app 模式 | 使用 `app` 参数只烧录 `build/arcs-mini.bin` |
| **设备死机/进不去 ADB** | cskburn 串口烧录 | 救砖恢复型，需手动进入 ROM Boot 模式；同样执行串口强制闭环 |
| **开发板有串口** | cskburn + 开发专用 Boot | 任何串口烧录都必须临时将 `boot-dev-autostart.bin` 写入 `0x0` |

### 判定"AP 代码是否改动"

按以下规则检查本次会话改动 / `git status` / 待提交 diff（任一命中即视为 AP 改动）：

- 触及 `apps/remote-ap/` 下的源码或配置。
- 触及 `arcs-sdk/` 中 AP 会编入的代码（HAL、驱动、RTOS 等）。
- 改动了 `apps/<app>/build_remote.cmake` 或 AP overlay / 配置。
- 不确定时走整包烧录更稳。

## 跨平台说明

### 串口设备命名

| 平台 | 典型串口路径 | 查找命令 |
| --- | --- | --- |
| **Linux** | `/dev/ttyACM0`, `/dev/ttyUSB0` | `ls /dev/tty*` |
| **macOS** | `/dev/cu.usbmodem*`, `/dev/cu.SLAB_USBtoUART*` | `ls /dev/cu.*` |
| **Windows** | `COM3`, `COM4`, ... | `mode` 或设备管理器 |

### 平台可用性

| 功能 | Linux | macOS | Windows |
| --- | --- | --- | --- |
| ADB 烧录 (`adb_download.sh` / `adb_download.ps1`) | ✅ | ✅ | ✅ (PowerShell) |
| cskburn 串口烧录 | ✅ | ✅ | ✅ |
| picocom (TTY 控制) | ✅ | ✅ | ❌ (仅 WSL 可用) |
| `script` 命令 (伪终端) | ✅ | ✅ | ❌ |

> **Windows 用户**: Git Bash 下没有 `script` 命令，串口日志抓取（run-log）需要通过 WSL 或使用 ADB 方式。Windows 原生 ADB 烧录优先使用 `adb_download.ps1`。

## 流程

### 1. 确定目标 App 与设备

- App 推断规则与 `build` skill 一致（用户指定 → 上下文推断 → 多选询问）。
- 目标设备：`adb devices` 唯一在线时直接用；多设备时让用户选择。
- 串口设备：按上表查找，多设备时让用户选择。

### 板型与 Boot 选择（ADB / 串口共用）

烧录前核对用户指定板型、目标构建目录 `CMakeCache.txt` 中的 `BOARD` 与设备身份；不一致时先解决，不按构建目录名或文件时间猜板型。串口号本身不能证明板型。

| 板型 | 资源目录 `<res-dir>` | 开发 Boot | 恢复用常规 Boot |
| --- | --- | --- | --- |
| `arcs_mini` | `res/arcs-mini` | `res/arcs-mini/boot-dev-autostart.bin` | `res/arcs-mini/boot.bin` |
| `arcs_mini3` | `res/arcs-mini3` | `res/arcs-mini3/boot-dev-autostart.bin` | `res/arcs-mini3/boot.bin` |

- Mini3 必须使用 Mini3 的开发 Boot、常规 Boot 和 AP，不能回退使用 Mini 的同名文件。其它板型按其资源与构建配置核对，不默认套用此表。
- `<res-dir>` 是下文命令中的占位符，执行前替换为所选资源目录；`build/` 同样替换为本次核对过的构建目录。
- 分区地址和镜像路径以所选目录的 `partition_table.json` 为准；相对路径以该资源目录为基准解析。开发 Boot 是临时覆盖项，常规 Boot 从分区表的 boot 项确定。
- 确认本次涉及的镜像均存在，记录开发 Boot 和恢复 Boot 的路径；缺少对应板型镜像时停止写入，不借用其它板型文件。
- 历史上只有 `arcs_mini` 时可以直接使用默认的 `res/arcs-mini`；加入 Mini3 后，必须根据目标设备板型选择对应资源目录。下文 ADB 示例以 Mini 为例，Mini3 将 `-S res/arcs-mini` 改为 `-S res/arcs-mini3`，并按需通过 `-B` 指定 `build-mini3`。

### 1b. 开发烧录前关闭云端应用 OTA（ADB / 串口共用，必须）

在目标设备仍运行正常固件、尚未进入 recovery / ROM Boot 模式时，先关闭云端应用更新，防止本地开发固件被云端 OTA 覆盖：

```bash
adb -s <serial> shell "kv set int user.disable_app_update 1"
adb -s <serial> shell "kv get int user.disable_app_update"
```

- `<serial>` 必须是步骤 1 已确定的目标设备；只有唯一设备时才可省略 `-s`。批量烧录时逐台设置并回读。
- ADB 不支持 one-shot 命令时进入交互 shell 执行；使用串口 shell 时执行相同的 `kv set int user.disable_app_update 1` 和 `kv get int user.disable_app_update`。
- 检查设备 shell 的实际回执，确认回读值为 `1` 后再进入烧录模式；不能仅凭 ADB 进程退出码判断成功。
- 若设备已处于 recovery、死机或没有可用 shell，不得声称 OTA 已关闭。可恢复正常业务 shell 时先恢复并设置；救砖必须先写入恢复镜像时，保持设备断网，恢复 shell 后立即设置并回读，再联网进行功能验证。无法隔离网络或无法回读时停止普通开发烧录流程并报告阻塞。
- 会擦除或覆盖 KV 的烧录操作同样须保持设备断网，写入后重新设置并确认值为 `1`，再恢复网络。
- 烧录后在业务 shell 可用时再次回读，并在最终回复中明确告知开发者：`user.disable_app_update=1` 已设置并保留，云端应用 OTA 已关闭；需要恢复时执行 `kv set int user.disable_app_update 0` 并回读确认。未经用户要求，不自动重新开启。

### 2a. 默认：ADB 整包烧录（推荐）

使用仓库根目录的 ADB 烧录脚本，`tools/adb` 只存放内置 ADB 工具。脚本支持单设备和多设备烧录：

只有 `arcs_mini` 目标可以沿用下面的默认资源目录；Mini3 必须将所有命令中的 `res/arcs-mini` 替换为 `res/arcs-mini3`。脚本会自动根据正常设备的 `product/model/device` 板型信息校验资源目录，但不会自动选择 `-S` 参数；匹配失败会在进入 recovery 前停止烧录。

```bash
# 默认模式：烧录 ap/tone/wake_word/emoji/respak/app（不烧 boot）
bash adb_download.sh -S res/arcs-mini

# app 模式：只烧录 build/arcs-mini.bin
bash adb_download.sh -S res/arcs-mini app

# 完整模式：额外烧录 boot.bin（首次烧录或 AP 改动后）
bash adb_download.sh -S res/arcs-mini boot
```

```powershell
# Windows 默认模式
powershell -ExecutionPolicy Bypass -File adb_download.ps1 -S res/arcs-mini

# Windows app 模式
powershell -ExecutionPolicy Bypass -File adb_download.ps1 -S res/arcs-mini app

# Windows 完整模式
powershell -ExecutionPolicy Bypass -File adb_download.ps1 -S res/arcs-mini boot
```

开发者按需求选择：

- 只改 CP / 应用代码：用 `app` 参数，只烧录 `build/arcs-mini.bin`。
- 改了静态资源（提示音、唤醒词、表情、respak 等）：用默认模式，烧录静态资源和 app。
- 首次烧录、boot 变更或需要恢复 boot：用 `boot` 参数。

**脚本执行流程**：
1. 检测 ADB 工具（自动适配 WSL 环境）
2. 扫描已连接设备，区分普通模式与 recovery (BOOT-*) 设备
3. 向普通设备发送 recovery 命令使其进入烧录模式
4. 等待设备进入 recovery 并识别 BOOT 序列号；多台相同 BOOT 序列号优先用 `transport_id` 区分
5. 推送固件到各分区
6. 重启设备并汇总结果

**环境变量**（可选覆盖默认值）：

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `MAX_DEVICES` | `10` | 最多支持的设备数量 |
| `RECOVERY_TIMEOUT` | `120` | 等待进入 recovery 超时秒数 |
| `POLL_INTERVAL` | `2` | 轮询 recovery 状态的间隔秒数 |
| `ADB_CMD` | 自动检测 | 手动指定 ADB 路径 |
| `BUILD_DIR` | `build` | `arcs-mini.bin` 所在构建目录 |
| `RES_DIR` | `res/arcs-mini` | 默认资源目录，可被 `-S` 覆盖 |

`-S` 指向包含 `partition_table.json` 的资源目录；脚本会按该分区表读取镜像地址和文件路径，跳过没有 `file` 的保留分区。`-B` 或 `BUILD_DIR` 可覆盖 `${BUILD_DIR}` 对应的构建输出目录。

**设备身份说明**：当前 CherryUSB 固件在正常模式下使用芯片 ID 作为 ADB serial，USB
`product`、`model` 和 `device` 字段使用真实板型（例如 `arcs_mini3`）。两个 ADB 脚本在烧录前会输出
`adb devices -l` 的身份行，接入多块板时先核对板型和芯片 ID；设备进入 recovery 后 serial 通常变为
`BOOT-*`，脚本再通过 USB 端口和 `transport_id` 关联前后两种身份。不要再按固定的
`FFBBCCDDEE001124` 序列号选择设备。

**分区映射示例**（Mini；实际以所选资源目录的分区表为准）：

| 分区 | 地址 | 文件 |
| --- | --- | --- |
| boot | `0x000000` | `res/arcs-mini/boot.bin` |
| ap | `0x040000` | `res/arcs-mini/ap.bin` |
| tone | `0x100000` | `res/arcs-mini/tone.bin` |
| wake_word | `0x200000` | `res/arcs-mini/wake_word.bin` |
| emoji | `0x380000` | `res/arcs-mini/emoji.bin` |
| respak | `0x440000` | `res/arcs-mini/respak.bin` |
| app (CP) | `0x600000` | `build/arcs-mini.bin` |

### 2b. 仅烧录 CP app 固件

仅在设备正常运行且 ADB 可用、且**仅改动 CP 代码**时使用 `app` 模式；脚本会自动进入 recovery、推送 `build/<project>.bin` 并重启设备，不需要手动执行 `adb shell recovery`。

```bash
bash adb_download.sh -S res/arcs-mini app
```

```powershell
powershell -ExecutionPolicy Bypass -File adb_download.ps1 -S res/arcs-mini app
```

- `<project>.bin` 名称由 `apps/<app>/CMakeLists.txt` 的 `project()` 决定（arcs-mini 为 `arcs-mini.bin`）。
- CP 分区地址以 `-S` 指定资源目录的 `partition_table.json` 中 `app` 分区为准（arcs-mini 当前为 `0x600000`）。

### 2c. 救砖：cskburn 串口烧录

用户明确指定串口烧录、开发板串口开发或设备无法进入 ADB 时使用。优先使用系统全局的 `cskburn`；没有则按平台使用仓库内 `tools/cskburn/cskburn` 或 `tools/cskburn/cskburn.exe`。

> **注意**：Linux/macOS 下首次使用需 `chmod +x tools/cskburn/cskburn` 确保可执行权限。

> **默认波特率**：cskburn 统一使用 `-b 1500000`。只有在已验证串口适配器和连线稳定时，才可尝试 `3000000` 或 `6000000` 提速。

**ARCS-MINI 串口烧录强制使用开发 Boot**：

`<res-dir>/boot-dev-autostart.bin` 是串口开发专用 Boot 镜像。**只要使用 cskburn 串口烧录，无论本次目标是 CP、AP、资源分区还是整包，都必须确保该文件在所有会覆盖 `0x0` 的操作之后写入 `0x0`。**

```bash
# 串口烧录其它分区时，可在同一命令中写入开发 Boot
cskburn -C arcs -b 1500000 -s <tty> --verify-all \
  0x0 <res-dir>/boot-dev-autostart.bin \
  0x600000 build/<project>.bin
```

- 该文件只替换 Boot 分区，不包含 AP、CP 和静态资源；首次整机恢复时还需烧录其它必要分区。
- 现有 `res/*/boot.bin` 等常规 `0x0` Boot 镜像用 cskburn 烧录并复位后不会直接进入业务，需要手动长按开机键。
- 不要用专用 Boot 覆盖 `<res-dir>/boot.bin`，也不要修改 `partition_table.json` 的默认引用；这样可避免改变现有 ADB/发布烧录流程。
- 开发专用 Boot 仅供串口开发期间临时使用；完成功能检查与日志分析后，必须按下文恢复原 Boot。

**CP 固件烧录**（仅改 CP）：

```bash
cskburn -C arcs -b 1500000 -s <tty> --verify-all \
  0x0 <res-dir>/boot-dev-autostart.bin \
  0x600000 build/<project>.bin
```

**明确只更新 AP + CP（保留现有资源）**：

确认设备已有所需资源，且本次没有资源变更时，可按所选分区表分别写入 AP、CP，无需为了更新 AP 强制整包烧录。例如 Mini3：

```powershell
.\tools\cskburn\cskburn.exe -C arcs -b 1500000 -s <tty> --verify-all `
  0x040000 res/arcs-mini3/ap.bin `
  0x600000 build/arcs-mini.bin `
  0x0 res/arcs-mini3/boot-dev-autostart.bin
```

**首次恢复或同时更新资源：整包烧录**：

```bash
cskburn -C arcs -s <tty> -b 1500000 --verify-all 0x0 build/<project>-all.bin

# 整包会覆盖 0x0，烧录完后必须再写入开发 Boot
cskburn -C arcs -s <tty> -b 1500000 --verify-all \
  0x0 <res-dir>/boot-dev-autostart.bin
```

`build/<project>-all.bin` 及常规 `res/*/boot.bin` 在 `0x0` 的启动行为与开发专用 Boot 不同；整包烧录后必须再将 `<res-dir>/boot-dev-autostart.bin` 单独写入 `0x0`。

- `<project>.bin` 名称由 `apps/<app>/CMakeLists.txt` 的 `project()` 决定（arcs-mini 为 `arcs-mini.bin`）。
- `<project>-all.bin` 由 `-DPACK_IMAGES=y` 生成；若不存在，提示先执行 `build` skill 整包编译。
- `--verify-all` 烧录后校验，确保写入正确。
- 设备无法响应时，需手动按 Boot 键上电或复位进入 ROM Boot 模式。
- **⚠️ 烧录完成后**：cskburn 会复位设备，串口可能需几秒才能完全释放。如需紧接着抓日志，先 `sleep 3`。

### 3. 串口烧录后：运行业务并检查日志（必须）

保持开发专用 Boot，让设备复位后直接进入业务。按 `run-log` skill 抓取日志；cskburn 烧录后先等待 3 秒释放串口，再使用 ADB shell、picocom 或 Windows `SerialPort` 采集输出。

- 在开发 Boot 下执行本次目标功能，确认业务流程已完整跑通。
- 检查日志中的 `error`、`assert`、`fault`、`panic`、超时、内存或栈异常，以及与本次功能相关的失败。
- 日志或功能还有问题时继续修复和验证，不得提前恢复原 Boot。
- 只有目标功能已跑通且日志无异常时，才进入下一步。

### 4. 开发任务结束：恢复原 Boot（必须）

任何串口烧录任务在目标功能跑通、日志确认无异常后，必须在交还设备前将原始 `boot.bin` 烧回 `0x0`：

```bash
cskburn -C arcs -b 1500000 -s <tty> --verify-all \
  0x0 <res-dir>/boot.bin
```

- 恢复命令必须保留 `--verify-all`；烧录或校验失败时，不得将设备视为已完成交付。
- 恢复后设备复位不直接进入业务是常规 Boot 的预期行为；需要运行时手动长按开机键。
- 恢复原 Boot 后不再主动改回开发 Boot；后续功能验收由用户在常规 Boot 下完成。

### 5. 恢复后：通知用户验证功能（必须）

原 Boot 烧录与 `--verify-all` 校验成功后，立即通知用户：

- 开发专用 Boot 已移除，`<res-dir>/boot.bin` 已恢复。
- 恢复后不会自动进入业务，请用户长按开机键启动。
- 请用户在常规 Boot 下验证本次目标功能，并反馈结果。
- 最终回复必须说明日志检查结果、原 Boot 的恢复/校验结果，以及用户需执行的验证动作。

**`<tty>` 跨平台替换**：

```
Linux:   /dev/ttyACM0 或 /dev/ttyUSB0
macOS:   /dev/cu.usbmodem* 或 /dev/cu.SLAB_USBtoUART*
Windows: COM3, COM4 等
```

### 6. 执行前后汇总

执行前简短列出：烧录方式、目标 app 与设备、写入的文件与分区/地址、触发整包烧录的依据（如适用）。串口烧录时还要汇总开发 Boot 写入、日志检查、原 Boot 恢复和用户验证通知四个闭环步骤。

所有烧录方式完成后都必须汇总关闭云端应用 OTA 的执行与回读结果，并提醒该设置保留在设备上；无法确认时如实说明原因，不得报告已关闭。

## 禁止事项

- 不在未确认设备 ID/串口时盲烧。
- 不硬编码分区地址，始终以 `-S` 指定资源目录的 `partition_table.json` 为准。
- 不在烧录失败后继续后续步骤；先排查再重试。
- 不得跳过串口烧录后的开发 Boot 写入，即使本次只烧 CP 或资源分区。
- 不得在日志检查通过前恢复原 Boot。
- 不得在开发任务结束后将 `boot-dev-autostart.bin` 留在设备 `0x0`；必须恢复 `<res-dir>/boot.bin` 并通知用户验证功能。

## 常见问题

### `ERROR: Failed opening device`

设备未进入 ROM Boot 模式（可能上次烧录异常中断导致设备卡在中间状态）。解决方法：

```bash
# Linux/macOS: 用 picocom 的 DTR/RTS 复位设备（退出时自动恢复高电平触发复位）
timeout 1 picocom -b 921600 --quiet --lower-dtr --lower-rts <tty>
sleep 3
# 然后重试烧录
```

> **Windows**: Git Bash 下无 picocom，需使用 WSL 或手动按 Boot 键 + 复位进入 ROM Boot 模式。

如果仍不行，需手动按 Boot 键 + 复位进入 ROM Boot 模式。

### 设备进不去 recovery / ADB 不识别

1. 检查 USB 线缆（部分线缆只充电不传数据）
2. 检查设备是否正常上电
3. `adb devices` 确认设备状态为 `device`
4. 尝试 `adb kill-server && adb start-server` 重启 ADB 服务
5. Windows 下检查 ADB 驱动是否安装

### 烧录后设备无法启动

1. 确认 `boot.bin` 未被意外损坏（默认不烧 boot）
2. 仅更新应用代码时用 `adb_download.sh -S res/arcs-mini app` 或 `adb_download.ps1 -S res/arcs-mini app`
3. 如 boot 确实损坏，需用 `adb_download.sh -S res/arcs-mini boot`、`adb_download.ps1 -S res/arcs-mini boot` 或 cskburn 整包恢复
