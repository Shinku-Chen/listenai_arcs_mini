# lisa_player

`lisa_player` 是 ARCS SDK 的音频播放模块。当前适配目标是用源码形式放入：

```text
arcs-sdk/modules/lisa_player
```

Lisa Player 自有源码采用 Apache License 2.0，详见 `LICENSE` 和 `NOTICE`。
第三方组件及二进制依赖仍适用各自许可证，不因本仓库采用 Apache-2.0 而被重新授权。


现在 `lisa_player` 主体和 `platform_track` 由 SDK 构建系统从源码编译生成。默认链接
预编译的 `avformat/libavformat.a`；内部构建也可以按需初始化私有子模块并从源码构建。

## 模块边界

当前开源适配边界如下：

```text
include/lisa_player.h      对外播放器 API
schedule/                  播放、demux、decode 调度流程
stream/                    URL、HTTP、file、memory 输入
track/                     平台音频输出适配
utils/                     队列、日志、PCM 处理、工具函数
avformat/avformat.h        lisa_player 访问 avformat.a 的最小 ABI 头
avformat/libavformat.a     非公开 avformat 静态库
avformat/source/           可选的私有 avformat 源码子模块
```

普通克隆不会初始化 `avformat/source`。公开侧仍可只使用 `avformat/avformat.h` 和
`avformat/libavformat.a`，无需访问私有源码仓库。

## 对外接口

播放器对外接口只保留一份：

```text
include/lisa_player.h
```

`components/app_player/player` 不再保留旧的 `lisa_player.h` 副本，也不再携带旧的
`liblisa_player.a`、`libplatform_track.a`。`app_player` 应通过 SDK include path 引用
`modules/lisa_player/include/lisa_player.h`。

## ARCS SDK 集成

启用 Kconfig：

```text
CONFIG_SDK_MODULE_LISA_PLAYER=y
```

在 SDK 模式下，`CMakeLists.txt` 会创建并编译：

```text
lisa_player
platform_track
```

并链接：

```text
avformat/libavformat.a
```

内部源码构建可增加 CMake 配置：

```text
-DLISA_PLAYER_BUILD_AVFORMAT_FROM_SOURCE=ON
```

CMake 会执行 `git submodule update --init --checkout -- avformat/source`，检出当前
`lisa_player` 提交锁定的 `libavformat` 版本并生成 `libavformat.a`。该过程不会自动
跟踪私有仓库的最新分支。默认配置仍使用预编译库，也不会拉取私有源码。

`lisa_player` 的 SDK 依赖来自父级 SDK，包括：

```text
components/lisa_http
components/lisa_net
modules/coreHTTP
modules/http_ssl
modules/mempool
modules/speexdsp
system/os
system/log
drivers/lisa_audio
drivers/lisa_device
```

MP3 解码库不再由 `lisa_player` 在最终链接阶段单独选择，而是在打包
`libavformat.a` 时合入。

AMR-NB 解码由 SDK 的 `modules/amr_decoder` 源码模块提供，播放器支持直接播放
带 `#!AMR\n` 文件头的文件。

独立 AMR-NB 编码由 SDK 的 `modules/amr_encoder` 提供，不依赖播放器。编码器
输入固定为 8 kHz、单声道、16-bit PCM，每次处理 160 个采样点（20 ms）。

## avformat.a 交付

`avformat` 源码来自非公开源码树，不随 ARCS SDK 默认开源包分发。公开构建使用内部
发布流程生成的静态库：

```text
modules/lisa_player/avformat/libavformat.a
```

该库需要满足：

- 使用目标 SDK 工具链和 ABI 构建。
- 已合入 MP3 解码依赖。
- 对外只依赖 SDK 提供的 OS、日志、内存、HTTP、mempool 等符号。

当前交付使用 `libavformat.a` 提供 WAV/MP3/HLS/TS/AMR-NB 能力，并通过
`libavformat_aac.a` 补充 AAC/M4A 解码。两个库由统一格式注册表组合，避免旧版
AAC/M4A 库覆盖新版 AMR-NB 实现。HLS/TS 场景仍仅覆盖 MP3 音频子流；OGG 源码
仍保留在私有 avformat 仓库中，但当前 SDK 构建不编译或启用 OGG 能力。

内部开发者也可以启用源码构建配置，使用提交锁定的 `avformat/source` 重新生成
`libavformat.a`。

## 构建验证

当前已验证的 SDK 构建命令：

```sh
cd <arcs-sdk>

ARCS_BASE=<arcs-sdk> \
NUCLEI_TOOLCHAIN_PATH=<nuclei-toolchain-path> \
./build.sh -S samples/media/app_player/local_fs -DBOARD=arcs_evb -j4
```

该构建会同时覆盖：

- `components/app_player`
- `modules/lisa_player`
- `modules/lisa_player/avformat/libavformat.a`
- `modules/lisa_player/track`

## 鉴权行为

鉴权逻辑保持与原始版本一致：`CSK6_PLATFORM` 和 `ARCS_PLATFORM` 默认认为已完成鉴权，
不启动鉴权定时器；其他平台启动原有的鉴权检查流程。

## 兼容性说明

当前源码保留 SDK 已使用的 ABI 入口，例如：

```text
lisa_player_set_decode_prepared_count
lisa_player_set_readstream_buf_size
```

这两个接口用于兼容已有调用方。完整动态 buffering 行为仍应以 `player-buffering` 分支的
实现为准。

## 发布前检查

发布或合入前需要确认：

- `avformat/libavformat.a` 已用目标 SDK 工具链重新打包，且为 `elf32-littleriscv`。
- `components/app_player/player` 目录下不再存在旧的 `lisa_player.h` 和闭源 `.a`。
- `avformat` 目录只保留公开 ABI 头，不包含非公开实现源码。
- 已核对并随发布物提供第三方组件许可证和 notice；特别需要确认合入
  `libavformat.a` 的 MP3 解码器许可证及再分发权限。
- 测试音频和独立仓历史构建脚本不随 SDK 模块分发。
