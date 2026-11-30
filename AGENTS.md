# AGENTS.md

## 项目概述

ARCS-MINI 语音助手固件，基于 LISTENAI ARCS SoC（RISC-V 双核 AP/CP 架构）。

## Skill 优先级

当任务与 PDK / ARCS 开发相关时，必须优先加载并遵循 `.agents/skills/` 下对应 skill 的 `SKILL.md`。
`.claude/skills/<skill>` 仅作为兼容入口，通过目录软链接指向 `.agents/skills/<skill>`，不要维护两份不同内容。

优先级规则：

1. 用户明确使用 `/xxx` 命令或直接点名某个 skill 时，加载该 skill。
2. 用户未点名但任务语义匹配时，自动加载最相关的 skill。
3. 同一任务涉及多个阶段时，按工作流顺序加载多个 skill，例如：协议设计 -> 编码 -> 编译 -> 测试 -> 提交。
4. skill 中的具体流程、命令、路径、注意事项优先于本文件的通用说明。
5. 如果 skill 缺失或与当前仓库实际情况冲突，先说明原因，再按本文件和本地代码上下文继续处理。

## 可用 Skills

以下列表以本仓库 `.agents/skills/` 当前实际存在的 skill 为准；处理对应任务时先读取相应目录下的 `SKILL.md`。

| Skill | 触发场景 | 说明 |
| --- | --- | --- |
| `build` | 编译、构建、重新构建 ARCS 语音助手工程 | 按 app、板型和构建目录执行构建并检查产物 |
| `coding` | 新增或修改应用逻辑、PDK 公共源码、ebus 消息、AT 命令、中间件、Kconfig/CMake | 遵循 ARCS/PDK 编码约定，并优先在 Lisem 模拟器验证后再实机烧录 |
| `commit` | 提交、commit、整理提交记录 | 按项目规范确定暂存范围、提交信息、submodule 顺序和推送顺序 |
| `device` | 引脚、pinmux、PWM/GPIO/I2C/SPI/UART、屏幕、panel、硬件选型、adb shell、设备配置、绑定云端应用 | 处理设备侧硬件适配、运行时配置和云端应用写入 |
| `flash` | 烧录、刷机、下载固件到设备 | 选择 ADB 或串口烧录；烧录前关闭并回读云端应用 OTA，完成后检查并汇报结果 |
| `local-memory` | 记住到本地、保存/查看/删除项目本地记忆 | 管理项目级本地记忆内容 |
| `mcp` | MCP 工具、tools/list、tools/call、工具描述、参数 schema、工具调用处理 | 新增工具强制使用无前缀普通名称；维护既有工具时保持原工具名不变 |
| `review` | 审查、review、代码检查 | 对 ARCS 工程代码进行专业审查，按主分支和项目约定检查问题 |
| `run-log` | 日志、log、运行输出、设备启动或运行问题 | 获取设备日志并分析启动、运行、崩溃和功能相关异常 |

### 安装 Lisem skill

`lisem` 是由官方 GitHub 仓库 `LISTENAI/Lisem` 提供的外部 skill，提供模拟器安装、设备操作、板型配置和固件回归指导。使用模拟器前先检查当前 coding agent 是否已安装该 skill；缺失时，按官方 `docs/agents.md` 的“安装 Lisem skill”指引，在支持 Skills CLI 的环境执行：

```bash
npx skills add LISTENAI/Lisem
```

其它客户端按其支持的 skill 安装方式添加官方仓库中的 `skills/lisem`。安装完成后，确认当前 agent 能发现并读取 `lisem` skill，再按其指引操作。

skill 本身不会安装 Lisem 程序，也不会代替 MCP 服务配置。本项目的模拟器程序优先通过下文的 `arcs-sdk/env.sh` / `arcs-sdk/env.ps1` 从指定国内 URL 安装；需要 MCP 时，按官方 `docs/agents.md` 配置客户端。只使用 CLI 的 agent 也可以按 skill 指引工作。

## 关键路径

- `apps/remote-ap`: AP 固件，负责算法
- `apps/arcs-mini`: CP 固件，主要业务逻辑
- `arcs-sdk/`: SDK 子模块，包含 HAL、驱动、组件和第三方库
- `arcs-sdk/boards/arcs_mini`: ARCS-MINI 板型配置
- `boards/arcs_mini_doll_v2`: 项目级 ARCS-MINI doll_v2 板型配置
- `arcs-sdk/boards/arcs_mini3`: ARCS-MINI3 板型配置
- `res/arcs-mini`: ARCS-MINI 相关静态资源（如提示音、唤醒词等），以及串口开发烧录专用的 `boot-dev-autostart.bin`
- `res/arcs-mini3`: ARCS-MINI3 独立静态资源、分区表和烧录 Boot/AP 镜像

如无特别说明，默认构建 `apps/arcs-mini` 应用；构建前先检查 ADB。只有唯一在线设备的版型信息完整、一致且能识别为支持的版型时，才按接入设备版型构建并显式传入 `-DBOARD=<board>`。没有设备、信息缺失、无法识别、多设备未选定目标，或 ADB 结果与用户指定版型冲突时，必须让用户明确指定版型后才能构建。不得使用默认值、历史构建、环境变量、缓存或文档示例推定版型。Mini 使用 `-DBOARD=arcs_mini`；Mini3 使用 `-DBOARD=arcs_mini3` 并配套 `res/arcs-mini3`；doll_v2 版型使用 `-DBOARD=arcs_mini_doll_v2`。

**主分支**: `arcs-mini/main`（非 `main`）。PR、审查、diff 基准均以此分支为准。

## 配置

该项目使用 Kconfig 组织配置。应用级配置位于 `apps/arcs-mini/prj.conf`。构建后可通过 `build/.config` 确定最终实际生效的配置。

## 环境搭建

按平台选择下面的安装方式。Linux / Windows 使用 SDK 环境脚本安装编译工具链和 Lisem；macOS ARM64 按下文分两步安装 Lisem 和编译工具链。Lisem 1.4.2 从指定的国内 OSS URL 下载完整应用包并校验 SHA-256；模拟器安装无需访问 GitHub，也不依赖 Python 安装器。下载包支持 Windows x86_64、Linux x86_64 和 macOS ARM64。脚本设置 `ARCS_BASE` / `NUCLEI_TOOLCHAIN_PATH` / `LISTENAI_TOOLS_PATH` / `LISEM_PATH` / `PATH`，安装失败会报告错误。

Lisem 安装在开发工具根目录的 `lisem/` 下，与脚本安装的 `gcc/`、`listenai-tools/` 同级；默认根目录为 `~/.listenai`（Windows 为 `$env:USERPROFILE\.listenai`），支持通过 `LISTENAI_HOME` 指定目录，`env.sh` 也兼容现有工具链目录和 `listenai-dev-tools/`。无参数执行会尝试补装缺失工具，已有可用 Lisem 时跳过下载；`setup` 会重装工具链及指定版本的模拟器，`check` / `info` 不下载。macOS 编译工具链使用下文的 Homebrew 安装方式。后续升级需同步更新 `arcs-sdk/env.sh` / `arcs-sdk/env.ps1` 中的版本、下载包和 SHA-256。更新前先停止使用该安装目录的模拟器实例和 worker；替换安装时会保留旧 Lisem 目录备份。

### Linux（含 WSL2）

在仓库根目录 `source` 一次：

```bash
source ./arcs-sdk/env.sh           # 检测 + 按需安装工具链和 Lisem + 设置环境
source ./arcs-sdk/env.sh check     # 单独跑一次完整环境体检
source ./arcs-sdk/env.sh setup     # 强制重装工具链和 Lisem
source ./arcs-sdk/env.sh info      # 打印当前 SDK / 工具链和 Lisem 路径
```

> **必须用 `source`**，直接执行 `./arcs-sdk/env.sh` 会立即退出。SDK 环境脚本独立完成工具链和模拟器安装，已有工具时避免重复下载。

### Windows（PowerShell）

```powershell
.\arcs-sdk\env.ps1               # 检测 + 按需安装工具链和 Lisem + 设置环境
.\arcs-sdk\env.ps1 check         # 单独跑一次完整环境体检
.\arcs-sdk\env.ps1 setup         # 强制重装工具链和 Lisem
.\arcs-sdk\env.ps1 info          # 打印当前 SDK / 工具链和 Lisem 路径
```

### macOS

macOS ARM64 按实测分两步安装，在仓库根目录执行（需已安装 Homebrew）：

```bash
# 第一步：通过 SDK 环境脚本安装 Lisem 模拟器并设置环境
source ./arcs-sdk/env.sh

# 第二步：通过 Homebrew 安装编译工具链
brew install listenai/tap/arcs-toolchain
```

macOS ARM64 实测中，首次 `source` 已成功安装 Lisem 1.4.2，但 GCC / listenai-tools 自动安装失败并报告未就绪；遇到该情况，继续执行第二步，通过 Homebrew 安装编译工具链。Homebrew 安装后的环境配置以其输出提示为准。

### 其它平台（跨平台 CI、FreeBSD 等）

直接用 Docker 镜像，环境已预装好：

```bash
docker pull ghcr.io/listenai/arcs-builder:latest --platform linux/amd64
docker run --rm --init -w $(pwd) -v $(pwd):$(pwd) --platform linux/amd64 \
    ghcr.io/listenai/arcs-builder:latest ./build.sh -S ./apps/arcs-mini -DBOARD=arcs_mini
```

## 构建

`build.sh`（Linux / macOS / WSL）和 `build.ps1`（Windows 原生 PowerShell）参数一一对应，按平台选一个即可。命令都在**仓库根目录**执行。

构建前必须按 `.agents/skills/build/SKILL.md` 先实际执行 `adb devices -l`，根据当次输出判断版型：唯一在线设备且版型信息完整、一致、可识别时按设备版型构建；其余情况必须让用户明确指定版型后才能执行。ADB 信息和现有构建缓存不能静默覆盖用户指定或代替冲突处理；下方命令仅展示各版型用法，应在设备识别或用户指定目标后执行。切换板型使用独立构建目录，避免复用其它板型的构建缓存。

**arcs-mini（`arcs_mini` 板型）**

```bash
./build.sh -S ./apps/arcs-mini -DBOARD=arcs_mini
```

```powershell
.\build.ps1 -S .\apps\arcs-mini -DBOARD=arcs_mini
```

**arcs-mini（`arcs_mini_doll_v2` 板型）**

```bash
./build.sh -S ./apps/arcs-mini -B build-doll_v2 -DBOARD=arcs_mini_doll_v2
```

```powershell
.\build.ps1 -S .\apps\arcs-mini -B build-doll_v2 -DBOARD=arcs_mini_doll_v2
```

**arcs-mini（`arcs_mini3` / Mini3 板型）**

Mini3 使用独立的 `arcs_mini3` board、`res/arcs-mini3` 资源目录和构建目录；不要复用 Mini 的构建目录或资源镜像。

```bash
./build.sh -S ./apps/arcs-mini -B build-mini3 -DBOARD=arcs_mini3
```

```powershell
.\build.ps1 -S .\apps\arcs-mini -B build-mini3 -DBOARD=arcs_mini3
```

**AP 核构建命令**

```bash
./build.sh -S ./apps/remote-ap -B build-remote-ap -DCONFIG_FILES=arcs_mini.conf -DBOARD=arcs_mini
```

```powershell
.\build.ps1 -S .\apps\remote-ap -B build-remote-ap -DCONFIG_FILES=arcs_mini.conf -DBOARD=arcs_mini
```

**Boot 构建命令**

Boot 源码位于 `arcs-sdk/system/uboot`，公开源码发布只保留 `apps/arcs-mini`；构建 Boot 时直接使用 SDK 内的板型配置文件。Mini 和 Mini3 必须使用独立构建目录，避免复用错误的 Kconfig 缓存。

```bash
./build.sh -C -S ./arcs-sdk/system/uboot -B build-boot-mini \
  -DCONFIG_FILES=arcs_mini.conf -DBOARD=arcs_mini -r
```

```powershell
.\build.ps1 -C -S .\arcs-sdk\system\uboot -B build-boot-mini `
  '-DCONFIG_FILES=arcs_mini.conf' -DBOARD=arcs_mini -r
```

```bash
./build.sh -C -S ./arcs-sdk/system/uboot -B build-boot-mini3 \
  -DCONFIG_FILES=arcs_mini3.conf -DBOARD=arcs_mini3 -r
```

```powershell
.\build.ps1 -C -S .\arcs-sdk\system\uboot -B build-boot-mini3 `
  '-DCONFIG_FILES=arcs_mini3.conf' -DBOARD=arcs_mini3 -r
```

两个构建目录都会生成 `boot.bin`。烧录时，Mini 使用 `res/arcs-mini/boot.bin`，Mini3 使用 `res/arcs-mini3/boot.bin`；Boot、应用和分区表必须来自同一板型。

Mini3 AP 核使用对应的配置文件和板型：

```bash
./build.sh -S ./apps/remote-ap -B build-remote-ap-mini3 -DCONFIG_FILES=arcs_mini3.conf -DBOARD=arcs_mini3
```

```powershell
.\build.ps1 -S .\apps\remote-ap -B build-remote-ap-mini3 -DCONFIG_FILES=arcs_mini3.conf -DBOARD=arcs_mini3
```

**其它平台**（跨平台 CI、FreeBSD 等）用 Docker 镜像直接跑：

```bash
docker run --rm --init -w $(pwd) -v $(pwd):$(pwd) --platform linux/amd64 ghcr.io/listenai/arcs-builder:latest \
  ./build.sh -S ./apps/arcs-mini -DBOARD=arcs_mini
```

## 烧录

### 先用模拟器验证

鼓励 coding agent 在构建成功后先用 Lisem 验证目标功能，再进行实机烧录。模拟器使用连字符板型 ID，SDK 的 CMake `BOARD` 使用下划线，两者对应如下：

| Lisem 板型 ID | SDK `BOARD` | SDK 板型目录 |
| --- | --- | --- |
| `arcs-mini` | `arcs_mini` | `arcs-sdk/boards/arcs_mini` |
| `arcs-mini3` | `arcs_mini3` | `arcs-sdk/boards/arcs_mini3` |
| `arcs-evb` | `arcs_evb` | `arcs-sdk/boards/arcs_evb` |
| `venusa-rd-evb` | `venusa_rd_evb` | `arcs-sdk/boards/venusa_rd_evb` |

以当前安装版本的 `lisem --json board-models --schema` 或 MCP `lisem_catalog` 返回的板型定义为准，同时核对固件的芯片、Flash 布局和外设接线。`arcs-mini-bt16` 是 16 MB Flash 布局变体，不能仅凭名称替换普通 Mini；项目级 `boards/arcs_mini_doll_v2` 等定制板型没有可直接等同的内置模拟器板型，需按实际接线配置并校验自定义板型。

先按上文“安装 Lisem skill”确认 skill 可用，再使用它完成实例创建、固件导入、启动和交互；先查看当前 CLI `--help` 或 MCP schema。使用本次构建生成的 LPK 和独立测试实例/设备库，按实际日志、画面或输出判断功能是否可用。固件功能测试由同级独立仓库 [arcs-mini-tests](https://cloud.listenai.com/CSKG836746/arcs-sdk/solutions/arcs-mini-tests) 维护；本仓库 CI 的 `firmware-test` 手动触发指定构建的测试并回收综合报告。测试运行时由测试仓库独立锁定，与环境脚本安装的 Lisem 版本独立维护。模拟器缺少所需外设或能力时记录验证范围和限制，再在实机补验。

### 开发烧录前关闭云端应用 OTA

在目标设备进入 recovery 或串口烧录模式前，先通过设备 shell 执行并回读：

```text
kv set int user.disable_app_update 1
kv get int user.disable_app_update
```

确认值为 `1` 后再烧录，防止云端应用 OTA 覆盖刚开发的固件；ADB 示例为 `adb -s <serial> shell "kv set int user.disable_app_update 1"`，再用同一设备回读。完整流程及无可用 shell 时的恢复处理见 `.agents/skills/flash/SKILL.md`。烧录完成后必须告知开发者：已设置 `user.disable_app_update=1`，云端应用 OTA 保持关闭；需要恢复时执行 `kv set int user.disable_app_update 0` 并回读确认，不要擅自重新开启。

### 首选：ADB 烧录

使用仓库根目录的 `adb_download.sh` / `adb_download.ps1`，按目标板型和改动范围选模式。历史上只有 `arcs_mini` 时可以直接使用默认的 `res/arcs-mini`，无需额外区分板型；加入 Mini3 后，必须按目标设备选择匹配的资源目录和分区表。脚本会校验正常 ADB 设备的板型，避免把 Mini 与 Mini3 资源混烧：

脚本会自动完成板型校验，但不会替你自动选择资源目录：`-S res/arcs-mini` 仍表示 Mini，`-S res/arcs-mini3` 表示 Mini3。资源目录与设备板型不匹配时，脚本会在进入 recovery 前直接停止。

```bash
# 推荐：只烧 CP app 固件（agent 开发通常只改 CP 代码，默认走这条）
bash adb_download.sh -S res/arcs-mini app
# 完整：烧 ap / tone / wake_word / emoji / respak / app（不烧 boot，CP + 资源改动时用）
bash adb_download.sh -S res/arcs-mini
# 整包：额外烧 boot.bin（更新 boot 时用）
bash adb_download.sh -S res/arcs-mini boot
```

```powershell
.\adb_download.ps1 -S res\arcs-mini app      # 推荐：只烧 CP app
.\adb_download.ps1 -S res\arcs-mini          # 完整：CP + 资源
.\adb_download.ps1 -S res\arcs-mini boot     # 整包：含 boot
```

Mini3 使用 `res/arcs-mini3`，并通过 `-B build-mini3` 选择前面构建的 CP 固件；只指定 `-S` 不会改变默认构建目录：

```bash
bash adb_download.sh -S res/arcs-mini3 -B build-mini3 app
bash adb_download.sh -S res/arcs-mini3 -B build-mini3
bash adb_download.sh -S res/arcs-mini3 -B build-mini3 boot
```

```powershell
.\adb_download.ps1 -S res\arcs-mini3 -B build-mini3 app
.\adb_download.ps1 -S res\arcs-mini3 -B build-mini3
.\adb_download.ps1 -S res\arcs-mini3 -B build-mini3 boot
```

完整工作流（多设备选择、recovery 等待、超时变量、常见错误恢复）见 `.agents/skills/flash/SKILL.md`。

### 降级：cskburn 串口烧录

仅在设备无法进入 ADB（救砖、boot 损坏、首次上电）时使用 `cskburn`。优先使用系统全局的 `cskburn`，没有就用仓库内 `tools/cskburn/`。详细命令、波特率、多分区烧录等说明保持与原版一致。

> **串口烧录强制闭环**：只要使用 `cskburn` 串口烧录，无论只烧 CP、单个资源分区还是整包，开发阶段都必须确保对应板型资源目录中的 `boot-dev-autostart.bin` 最后被写入 `0x0`，使设备复位后直接进入业务。Mini 使用 `res/arcs-mini`，Mini3 使用 `res/arcs-mini3`，开发 Boot、常规 Boot、AP 和分区表必须与目标板型匹配。如果整包烧录会覆盖 `0x0`，须在整包烧录后再单独烧录开发 Boot。完成开发和功能检查后，先在开发 Boot 下抓取并分析日志；确认日志无异常后，必须将对应板型的 `boot.bin` 烧回 `0x0`，最后通知用户长按开机并验证目标功能。

以下串口命令以 `arcs_mini` 和 `build/` 为例；Mini3 须使用 `res/arcs-mini3` 和 `build-mini3/`，分区地址以所选资源目录的 `partition_table.json` 为准。

```bash
# 串口更新 CP app 时，必须同时写入开发 Boot
cskburn -C arcs -b 1500000 -s /dev/ttyACM0 --verify-all \
  0x0 res/arcs-mini/boot-dev-autostart.bin \
  0x600000 build/arcs-mini.bin

# 完成开发并确认日志无异常后：必须恢复原 Boot
cskburn -C arcs -b 1500000 -s /dev/ttyACM0 --verify-all 0x0 res/arcs-mini/boot.bin
```

* `-s` 指定了串口设备，Linux 下通常是 `/dev/ttyACM0` 或 `/dev/ttyUSB0`，Windows 下可能是 `COM3` 等，Mac 下通常是一个 `/dev/cu.` 开头的路径
* `-b` 指定烧录波特率，本项目默认使用 `1500000`；只有在已验证串口适配器和连线稳定时，才尝试 `3000000` 或 `6000000` 提速
* 支持多个地址同时烧录，如 `0x40000 ./res/arcs-mini/ap.bin 0x100000 ./res/arcs-mini/tone.bin`，各个分区的地址可参考 `res/arcs-mini/partition_table.json` 中的定义

## 日志

### 首选：ADB shell 日志

使用下面这条 ADB 命令抓日志：先重启设备，等待 USB/ADB 重新枚举上线，再抓取 10 秒 shell 输出到 `./tmp/run-log.txt`。命令在仓库根目录执行：

```bash
mkdir -p ./tmp && adb shell reboot && adb wait-for-device && timeout 10 adb shell 2>&1 > ./tmp/run-log.txt
```

命令组成：
* `mkdir -p ./tmp`：确保日志目录存在，不存在就创建。
* `&&`：串联命令，前一步成功后才继续下一步，避免目录或 ADB 操作失败后继续误抓。
* `adb shell reboot`：通过 ADB 让设备重启，便于抓重启后的启动阶段日志。
* `adb wait-for-device`：阻塞等待设备 USB 枚举并重新进入 ADB 在线状态。
* `timeout 10 adb shell`：进入设备 shell 并采集 10 秒输出；要抓更久就调整 `10`。
* `2>&1 > ./tmp/run-log.txt`：按当前顺序，标准输出写入 `./tmp/run-log.txt`，本地 ADB 错误仍可能打印在终端；若要把标准错误也写入文件，改成 `> ./tmp/run-log.txt 2>&1`。

### 降级：串口日志（无 ADB 时）

开发板带串口或设备进不了 ADB 时按平台选一种：

#### Linux / macOS / WSL：picocom

串口适配器的 DTR 连接了设备的**烧录模式选择**引脚（低电平=烧录模式，高电平=正常运行），RTS 连接了设备的**复位**引脚（低电平=复位，高电平=释放）。使用 picocom 的 `--lower-dtr --lower-rts` 确保设备处于已知状态：picocom 退出后 DTR/RTS 自动恢复高电平，设备随即复位启动。

```bash
timeout 1 picocom -b 921600  --lower-dtr --lower-rts  /dev/ttyACM0 > ./run-log.log
```

* `timeout` 指定采集日志的时长，单位秒（默认 10）
* `-b` 指定波特率，只能是 `921600`
* `--lower-dtr --lower-rts`：picocom 运行期间拉低 DTR/RTS，退出后自动恢复高电平触发设备复位启动
* `/dev/ttyACM0` 为串口设备，也可能是 `/dev/ttyUSB0`，需要与烧录时使用的设备一致
* `> ./tmp/run-log.txt` 指定日志保存的路径

> **⚠️ cskburn 烧录后串口粘滞问题**：cskburn 烧录完成并复位设备后，串口设备可能需要几秒才能完全释放并稳定。如果在烧录后**立即**用 picocom 抓日志，可能抓到空文件或乱码。**解决方法**：烧录后等待 3~5 秒再启动 picocom，或用 `sleep 3 && timeout 10 picocom ...` 串行执行。

#### Windows 原生：PowerShell `System.IO.Ports.SerialPort`

Git Bash 下没有 picocom，直接用 PowerShell 内置的 `SerialPort` 类即可。波特率固定 `921600`：

```powershell
$port = New-Object System.IO.Ports.SerialPort COM8, 921600, None, 8, One
$port.Open()
$t = [DateTime]::Now.AddSeconds(10)
while ([DateTime]::Now -lt $t) {
    $d = $port.ReadExisting()
    if ($d) { Write-Host -NoNewline $d }
    Start-Sleep -Milliseconds 50
}
$port.Close()
```

* 把 `COM8` 换成实际的串口号（设备管理器里查，或 `mode` 列出）。
* `921600` 是本项目固定波特率，需要改时再调。
* 想存到文件：把 `Write-Host -NoNewline $d` 换成 `Add-Content -Path ./tmp/run-log.txt -Value $d -NoNewline`，并先 `New-Item -ItemType File -Force ./tmp/run-log.txt | Out-Null`。
* DTR/RTS 控制有限：如需复位后立即抓启动日志，先用烧录脚本触发设备重启，再立刻跑上面这段。

完整抓取流程、日志分析模式、shell 命令速查见 `.agents/skills/run-log/SKILL.md`。


## 崩溃分析

```bash
riscv64-unknown-elf-addr2line -e build/arcs-mini -a 0xAAAAAAAA 0xBBBBBBBB
```

同理，非 Linux 平台需要使用 Docker：

```bash
docker run --rm --init -w $(pwd) -v $(pwd):$(pwd) --platform linux/amd64 ghcr.io/listenai/arcs-builder:latest \
  /opt/arcs/gcc/bin/riscv64-unknown-elf-addr2line -e build/arcs-mini -a 0xAAAAAAAA 0xBBBBBBBB
```

## 提交规范

- 以当前仓库的用户身份提交，末尾附加 `Co-Authored-By` 带上实际的模型和版本信息，如 `Co-Authored-By: Claude Opus 4.6 <noreply@anthropic.com>`
- 提交信息使用 conventional commits 格式，中文描述，如 `fix(player): 修复唤醒提示音随机选择在特定数量下可能死循环的问题`，并附上必要的情况说明
- 保持合理的提交粒度，原子性提交

<!-- ai-docs:begin -->
## AI 开发规范在另一个仓库（本仓只做镜像）

本仓有两个用途：**① `master` 只同步上游**（只读快照）；**② 固件代码按功能开 `feat/*` 分支**放这里。
个人文档**不放本仓**，全部在 `Shinku-Chen/listenai_arcs_mini_doc`。

**改代码前，先读文档仓的固件文档**（那边是唯一真相源）：

| 我要…… | 去文档仓读 |
|---|---|
| 板型红线、内存预算、分区地址、BLE/LVGL/按键约定 | `docs/firmware/conventions.md` |
| 开发流程：分支 → 构建 → 烧录 → 真机验收 → 提交 → 回滚 | `docs/firmware/process.md` |
| 目录地图、启动流程、`voice_msg` 消息总线 | `docs/firmware/architecture.md` |
| 真机踩坑集（SRAM 溢出 / ADB_LIBUSB / 冷复位 / GATT 注册…） | `docs/firmware/pitfalls.md` |
| 固件仓自带手册摘要（构建、烧录三模式、日志、skills） | `docs/firmware/arcs-mini-repo.md` |
| 本仓（镜像）机制：快照同步、剔除 samples、`CONFIG_MINIAPP=n` | `docs/firmware/upstream-mirror.md` |
| mini3 引脚定义（板级事实） | `docs/hardware/board-arcs-mini3.md` |
| 小程序（Lua）开发 | `docs/development/` |

仓库：<https://github.com/Shinku-Chen/listenai_arcs_mini_doc>

**本仓四条硬规则**（同步时由脚本自动维护，不要手改）：
1. `master` 是上游快照，**不要直接提交**；固件功能开 `feat/<功能>` 分支（从 `master` 切）。
2. `arcs-sdk/samples/` 不入镜像，因而 `apps/arcs-mini/prj.conf` 是 **`CONFIG_MINIAPP=n`**；
   要小程序能力时从上游取回 `samples/subsys` 再打开。
3. 本仓不放文档/规范：新东西一律写进文档仓。
4. 同步用 `.github/scripts/sync-upstream.ps1` / `.sh`（Actions 每周一自动跑），不要手工改上游文件；
   同步后功能分支用 `git merge origin/master` 跟上。
<!-- ai-docs:end -->
