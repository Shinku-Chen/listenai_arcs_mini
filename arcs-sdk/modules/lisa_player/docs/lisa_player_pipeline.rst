lisa_player 播放流水线
======================

概览
----

``lisa_player`` 内部采用多线程 flow 流水线。核心处理链路为：

.. code-block:: text

   stream -> probe -> demux -> decode -> play -> track

其中 ``demux``、``decode``、``play`` 都基于 ``flow_base`` 抽象，拥有统一的
start/pause/resume/stop/seek 控制接口。

职责划分
--------

``stream`` 负责：

- 打开本地文件、HTTP/HTTPS、内存流或推流输入。
- 提供顺序读取、关闭和必要的 seek/interrupt 能力。
- 屏蔽底层数据源差异。

``probe`` 负责：

- 读取少量头部数据。
- 判断音频格式。
- 输出 ``AVCodecFormat``。

``demux`` 负责：

- 解析容器或帧结构。
- 提取音频帧。
- 处理 duration 和 seek。
- 将帧数据写入 demux 输出队列。

``decode`` 负责：

- 初始化对应 codec。
- 从 demux 队列读取帧数据。
- 解码为 PCM。
- 根据设备需求处理重采样、声道、位宽等。
- 将 PCM 写入 decode 输出队列。

``play`` 负责：

- 从 decode 队列读取 PCM。
- 控制播放开始、暂停、停止和完成状态。
- 调用 ``lisa_track_write`` 输出数据。

``track`` 负责：

- 打开和配置平台音频设备。
- 写 PCM 数据。
- 处理设备 drain、close、owner id、音量等平台相关逻辑。

线程模型
--------

播放器本身有一个消息线程。demux、decode、play 可以各自拥有处理线程，线程栈大小
和优先级由平台配置或 CMake 宏控制。

典型控制路径：

.. code-block:: text

   lisa_player_play()
        |
        v
   push PLAYER_MSG_PLAY
        |
        v
   player thread
        |
        v
   start demux/decode/play flows

典型数据路径：

.. code-block:: text

   +----------+     +----------+     +----------+
   |  demux   | --> |  decode  | --> |   play   |
   +----------+     +----------+     +----------+
       |                |                |
       v                v                v
   demux queue     decode queue       track write

Queue Buffer
------------

流水线之间通过 ``queue_buffer`` 传递数据。这样每个阶段可以独立运行，并通过队列
吸收读取、解码和播放之间的速度差异。

主要队列：

- demux queue：demux 输出，decode 输入。
- decode queue：decode 输出，play 输入。

相关配置：

- ``DEMUX_DATA_QUE_COUNT``
- ``DEMUX_DATA_QUE_SIZE``
- ``DECODE_DATA_QUE_COUNT``
- ``DECODE_DATA_QUE_SIZE``

内存模型
--------

播放器创建时会初始化 mempool，并为关键队列和线程栈分配内存。不同平台可选择普通
内存或 SRAM 内存。

主要内存项：

- ``DEMUX_DATA_QUE_SIZE``：demux 队列缓冲。
- ``DECODE_DATA_QUE_SIZE``：decode 队列缓冲。
- ``DEMUX_DATA_TD_STACK_SIZE``：demux 线程栈。
- ``DECODE_DATA_TD_STACK_SIZE``：decode 线程栈。
- ``PLAY_DATA_TD_STACK_SIZE``：play 线程栈。
- ``LISA_PLAYER_MEMPOOL_OTHER``：其他临时内存池空间。

Seek 流程
---------

Seek 由播放器线程协调。大致流程：

1. 应用调用 ``lisa_player_seek`` 或 ``lisa_player_seek_sync``。
2. 播放器标记 seeking 状态。
3. demux 根据格式和输入源定位到目标时间附近。
4. decode/play 清理旧数据。
5. demux/decode/play 继续推送新位置的数据。
6. 完成后回调 ``PLAYER_EVT_SEEK_COMPLETE``。

不是所有格式或数据源都支持 seek。demux 层需要明确返回不支持，而不是静默失败。

Stop/Reset 流程
---------------

Stop 和 reset 需要同时处理控制和数据：

- 中断 stream 读取。
- 停止 demux/decode/play 线程。
- 清理 queue buffer。
- 释放 codec 和 track 资源。
- 更新播放器状态。
- 必要时通知同步等待的信号量。

这也是播放器中最容易出现死锁或资源泄漏的路径，修改时需要重点验证。

错误传播
--------

demux、decode、play 任一阶段出错都会通过 flow event 回传给播放器线程。播放器线程
再统一处理错误、reset 流水线，并通过 ``PLAYER_EVT_ERROR`` 通知应用。

典型错误来源：

- stream read/seek 失败。
- 格式探测失败。
- demux 解析失败。
- codec 初始化或解码失败。
- track 写设备失败。
- 内存分配失败。

扩展建议
--------

新增格式时：

1. 由模块维护方同步更新 ``avformat`` 交付物中的格式探测、解封装或解码能力。
2. 如公开侧需要读取新的格式元数据，只在 ``avformat/avformat.h`` 增加最小 ABI
   声明，避免暴露 avformat 内部实现头。
3. 替换 SDK 模块中的 ``avformat/libavformat.a``。
4. 在 scheduler 创建路径中确保格式能映射到正确 demux/decode。
5. 增加本地文件、网络流和异常文件测试。
