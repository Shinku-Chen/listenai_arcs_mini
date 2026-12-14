lisa_player
===========

概览
----

``lisa_player`` 提供嵌入式音频播放库能力，对外以 C API 形式交付，客户侧主要
包含 ``include/lisa_player.h`` 并链接生成的 ``lisa_player`` 库。

它负责把本地文件、HTTP/HTTPS 音频、内存流或应用层推送的 PCM 数据，统一接入到
播放器内部流水线，并完成格式探测、解封装、解码、重采样/音量处理和平台音频输出。

当前代码支持的典型音频格式包括：

- PCM
- WAV
- MP3
- HLS
- TS
- OGG 源码保留，但当前 SDK 构建不启用

其中 HLS/TS 当前仅覆盖 MP3 音频子流。OGG 不参与当前 SDK 构建。

职责与边界
----------

``lisa_player`` 负责：

- 提供播放器创建、销毁、播放、暂停、恢复、停止、seek、状态查询等公开 API。
- 解析播放 URL，并选择本地文件、HTTP、内存流或推流输入路径。
- 探测音频格式并创建对应的 demux/decode/play 流水线。
- 管理播放器线程、消息队列、信号量、互斥锁和内存池。
- 将播放事件通过 ``player_callback`` 通知应用层。
- 通过 track 层适配不同平台的音频设备输出。

它不负责：

- 应用层播放列表、策略调度或 UI 状态管理。
- 业务侧网络鉴权、账号体系或资源授权。
- 平台音频驱动本身的实现。
- 第三方 codec/TLS/HTTP 组件的源码维护。

模块结构
--------

核心目录如下：

- ``include``：公开 API，主要是 ``lisa_player.h``。
- ``schedule``：播放器主状态机、消息线程、demux/decode/play 调度。
- ``stream``：URL、文件、HTTP、内存流和推流输入。
- ``avformat``：公开 ABI 头和预编译 ``avformat/libavformat.a``。
- ``track``：ARCS SDK 音频输出实现。
- ``utils``：queue buffer、ring buffer、重采样、音量、日志等工具。
- ``lisa_porting``：历史 porting 说明和兼容辅助 include；SDK 构建使用父级
  ``system/os`` 和 ``system/log``。
- ``demo``：保留的源码示例，不参与 ARCS SDK 模块默认构建。

数据流
------

典型播放路径如下：

1. 应用调用 ``lisa_player_create`` 创建播放器实例。
2. 应用调用 ``lisa_player_seturl`` 设置资源路径。
3. 应用调用 ``lisa_player_play`` 发起播放。
4. 播放器线程打开数据源并探测格式。
5. 创建 ``demux``、``decode``、``play`` 三段 flow。
6. ``demux`` 从 stream 读取数据并拆出音频帧。
7. ``decode`` 将音频帧解码成 PCM，并按设备能力处理格式。
8. ``play`` 从 decode 队列取 PCM，调用 ``track`` 写入音频设备。
9. 播放完成或出错后，播放器通过 callback 通知应用层。

流程图
------

.. code-block:: text

   +-------------------+
   |    Application    |
   | lisa_player API   |
   +---------+---------+
             |
             v
   +-------------------+
   |   lisa_player_t   |
   | message thread    |
   +---------+---------+
             |
       prepare/play/seek
             |
             v
   +---------+---------+      +----------------+
   |       stream      |<-----| file/http/mem  |
   +---------+---------+      +----------------+
             |
             v
   +-------------------+
   |  probe format     |
   +---------+---------+
             |
             v
   +---------+---------+     +---------+---------+     +---------+---------+
   |       demux       | --> |       decode      | --> |        play       |
   +---------+---------+     +---------+---------+     +---------+---------+
                                                                 |
                                                                 v
                                                         +-------+-------+
                                                         |     track     |
                                                         | audio device  |
                                                         +---------------+

公开 API
--------

常用 API 分组如下：

- 生命周期：``lisa_player_create``、``lisa_player_destory``
- 资源设置：``lisa_player_seturl``
- 控制：``lisa_player_play``、``lisa_player_pause``、``lisa_player_resume``、
  ``lisa_player_stop``、``lisa_player_reset``
- Seek：``lisa_player_seek``、``lisa_player_seek_sync``
- 查询：``lisa_player_get_state``、``lisa_player_get_duration``、
  ``lisa_player_get_pos``、``lisa_player_get_format``
- 音量：``lisa_player_set_vol``
- 推流：``lisa_player_put_stream_data``
- 事件：``lisa_player_set_callback``

配置项
------

当前 ARCS SDK 构建相关配置包括：

- ``CONFIG_SDK_MODULE_LISA_PLAYER``：是否启用 ``lisa_player`` SDK 模块。
- ``CONFIG_SDK_MODULE_LISA_PLAYER_DECODE_LOG_AUDIO_CACHE``：是否打开解码缓存日志。
- 预编译 avformat 静态库固定放在
  ``modules/lisa_player/avformat/libavformat.a``。

注意事项
--------

- 对客户稳定暴露的头文件是 ``include/lisa_player.h``，内部头文件不建议作为 SDK
  API 使用。
- ``lisa_player`` 是多线程流水线模型，stop/reset/seek 路径需要关注线程退出和
  队列清理。
- third-party 依赖需要由公开源码包或上层 SDK 提供，不能依赖内部私有仓库。
- 新增公开格式时应同时考虑公开 ABI 头和 ``avformat/libavformat.a`` 的版本匹配。
- 当前支持格式以上文列表为准。
