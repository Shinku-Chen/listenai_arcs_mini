lisa_player 平台适配说明
========================

概览
----

``lisa_player`` 的平台适配主要分为两层：

- ``lisa_porting``：操作系统抽象层。
- ``track``：音频设备输出适配层。

前者解决线程、队列、锁、信号量、时间、内存和日志问题；后者解决具体平台如何打开
声卡或音频设备并写入 PCM。

OS 抽象层
---------

``lisa_porting`` 提供统一的 ``lisa_*`` API。播放器核心代码通过这些 API 工作，
而不直接依赖具体 OS 或平台 SDK。

主要接口族：

- ``lisa_mem``：普通内存和 SRAM 内存分配。
- ``lisa_thread``：线程创建、退出和管理。
- ``lisa_queue``：消息队列。
- ``lisa_semaphore``：信号量。
- ``lisa_mutex``：互斥锁。
- ``lisa_timer``：定时器。
- ``lisa_time``：tick 和延时。
- ``lisa_log``：日志。

ARCS SDK 集成：

在 ``arcs-sdk/modules/lisa_player`` 中，``lisa_*`` API 由父级 SDK 的
``system/os`` 和 ``system/log`` 提供；历史独立仓的 Linux/FreeRTOS/Zephyr
porting 实现不随 SDK 模块分发。

音频 Track 层
-------------

``track`` 目录提供音频输出适配。ARCS SDK 构建只编译 ``arcs_track.c``。

历史独立仓曾包含多平台 track 实现；SDK 模块提交时应只保留当前 SDK 需要的实现。

- ``arcs_track.c``

Track 层需要完成：

- 打开音频设备。
- 根据采样率、声道、位宽配置设备。
- 写 PCM 数据。
- 处理 underrun、drain、close。
- 设置音量。
- 配合 owner id 管理多播放器实例访问。

新增平台步骤
------------

新增一个平台通常需要：

1. 新增 ``track/<platform>_track.c``。
2. 实现 ``schedule/track/audio_track.h`` 中定义的音频输出接口。
3. 在 ``track/CMakeLists.txt`` 中加入 SDK 构建规则。
4. 在根 ``CMakeLists.txt`` 或工具链文件中增加平台宏。
5. 配置 include 路径、link 路径和平台音频库。
6. 根据平台内存情况调整队列大小和线程栈大小。
7. 做本地文件、在线流、stop/reset/seek、长时间播放测试。

典型 CMake 片段
---------------

示例：

.. code-block:: cmake

   set(CROSS_PLATFORM_NAME MYBOARD-LINUX)
   add_definitions(-DLISA_PLATFORM_TRACK)
   add_definitions(-DMYBOARD_PLATFORM)
   add_definitions(-fPIC)

然后在 ``track/CMakeLists.txt`` 中加入对应源码：

.. code-block:: cmake

   file(GLOB_RECURSE PLATFORM_TRACK_SRC "./myboard_track.c")

内存和线程配置
--------------

常见可调宏：

- ``DEMUX_DATA_QUE_COUNT``
- ``DEMUX_DATA_QUE_SIZE``
- ``DEMUX_DATA_TD_STACK_SIZE``
- ``DECODE_DATA_QUE_COUNT``
- ``DECODE_DATA_QUE_SIZE``
- ``DECODE_DATA_TD_STACK_SIZE``
- ``PLAY_DATA_TD_STACK_SIZE``
- ``LISA_PLAYER_TD_STACK_SIZE``
- ``LISA_PLAYER_MEMPOOL_OTHER``

资源较紧张的平台应重点关注：

- MP3 解码栈大小。
- HLS/HTTP 在线播放缓冲。
- 重采样和混音临时 buffer。
- demux/decode 队列深度。

依赖适配
--------

不同平台可能由 SDK 或系统提供第三方组件：

- ``mempool``
- ``speexdsp``
- ``mp3dec``
- ``coreHTTP``
- ``http_ssl``
- ``mbedtls``
- ALSA 或平台私有音频库

ARCS SDK 构建中，相关 third-party 依赖由父级 SDK 模块提供，``lisa_player`` 不再
维护独立仓历史 third-party 布局。

验证清单
--------

平台适配完成后建议至少验证：

- WAV/MP3 本地文件播放。
- 播放中 stop 和 stop_sync。
- pause/resume。
- seek 成功和 seek 不支持两类路径。
- 播放完成事件。
- 音量设置。
- 声卡打开失败和写失败处理。
- 连续创建/销毁播放器是否泄漏。
- 在线播放场景下网络断开、超时和重连。
