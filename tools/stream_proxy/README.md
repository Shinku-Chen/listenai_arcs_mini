# TTS 限速调试代理

让设备的鉴权、对话 WebSocket、TTS 音频和字幕流经过电脑，分别注入限速或停顿。
用于判断播放卡顿是单纯断粮，还是进一步阻塞了字幕取消、WS 收包等路径。

## 启动

使用 Python 3.10 或更新版本，在仓库根目录执行：

```sh
python3 -m venv tmp/stream-proxy-venv
tmp/stream-proxy-venv/bin/python -m pip install -r tools/stream_proxy/requirements.txt
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py serve \
  --public-url http://192.168.1.100:8080
```

将示例 IP 替换成电脑的实际局域网地址。设备与电脑需要互通，电脑防火墙需允许 TCP 8080，
Wi-Fi 不能开启客户端隔离。服务前台运行，Ctrl+C 停止。
默认监听 `0.0.0.0:8080`，控制接口只监听 `127.0.0.1:8081`。
改端口时同时修改 `--port`、`--public-url` 和设备 KV；控制端口使用 `--control-port`。

上游默认 `http://api.listenai.com`，与正常生产固件一致。
非生产环境用 `--upstream` 指定对应的 HTTP(S) origin；代理不会根据设备 mode 自动切换上游。
电脑到 HTTPS 上游会校验证书，设备到电脑使用 HTTP/WS；仅用于可信局域网调试。
设备原有 PID、SID、鉴权和对话协议继续使用，代理不模拟云端回复。

## 固件配置

按项目 build skill 核对目标设备板型后，为 **Mini3** 使用独立构建目录：

```sh
./build.sh -S ./apps/arcs-mini -B build-mini3-proxy \
  -DBOARD=arcs_mini3 -DCONFIG_CLOUD_DEBUG_PROXY=y
```

该开关默认关闭，只在 app 内包装 `lsc_init`，不修改 SDK、播放器或音频驱动。
未设置 KV 时仍使用原来的云端配置。烧录遵循项目 flash skill，并显式选择设备序列号。

在目标设备 shell 设置电脑地址，然后重启：

```text
kv set string user.cloud_proxy 192.168.1.100:8080
kv get string user.cloud_proxy
reboot
```

KV 只接受 `IPv4/主机名:端口`，不要写 `http://`。错误的非空配置会拒绝云端初始化。
日志出现 `Cloud debug proxy active` 表示固件使用代理；电脑日志出现 `auth status=200`、
`ws connected` 和 `stream start ... kind=audio/text` 才分别证明对应链路实际经过代理。
电脑 IP 改变时需要更新 KV 并重启。

恢复直连：

```text
kv del user.cloud_proxy
reboot
```

## 实验控制

在另一个终端运行以下命令。所有速率单位均为 **字节/秒**，每条连接的每个方向单独计速，0 表示不限速。
`audio`、`text`、`ws` 分别对应音频、字幕、WS 下行；`uplink` 对应设备到云端的 WS 上行，
包含语音、控制消息和 Ping/Pong，保持原有消息顺序。`all` 同时设置四类。
鉴权和 HTTP 请求头不受限速控制。控制立即影响已有连接。

```sh
# 查看配置和活动流（接收/发出的字节数）
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py status

# 音频限速 4 KiB/s，字幕和 WS 保持正常
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control audio --rate 4096

# 单独限制 WS 上行为 2 KiB/s（切换实验前先恢复全部通道）
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control uplink --rate 2048

# 播放中暂停音频 5 秒，之后恢复原速率
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control audio --pause 5

# 每条新音频流发送约 8 KiB 后停 5 秒；供重复实验使用
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control audio \
  --rate 0 --stall-after 8192 --stall-for 5

# 暂停字幕 130 秒，期间尝试打断并发起下一轮对话，观察 WS
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control text --pause 130

# 立即恢复全部通道；后续连接也不再注入故障
tmp/stream-proxy-venv/bin/python tools/stream_proxy/proxy.py control all \
  --rate 0 --pause 0 --stall-after 0 --stall-for 0
```

`--pause` 是从控制命令生效时开始计时，期间建立的新连接也受影响。
`--stall-after` / `--stall-for` 在每条流中触发一次，HTTP 按最多 1024 字节的发送块、WS 按完整消息判断阈值；
设 `--stall-after 0` 可从首块起停顿。已触发过的连接不会再次触发，下一次请求重新计数。
只指定部分选项会保留其它选项；切换实验前先执行恢复命令。

建议依次做：不限速基线 → 仅音频限速/暂停 → 仅字幕暂停并打断 → 必要时单独暂停 WS。
同步记录串口日志、电脑代理日志和听到的声音；比较是正常静音等待，还是末尾音频反复循环。
不要直接给全部通道限速来验证“音频卡顿导致 WS 超时”，否则 WS 超时可能就是人为限速造成的。

## 行为和边界

- 音频 URL 从云端 `sub=tts` 的 Base64 `content` 或 `type=TTS` 的 `url` 改写；
  字幕 URL 从 `nlp_origin=reply_text` 的 `nlp.stream_url` 改写。其它消息保持原样。
- URL 映射保存于代理内存，最多 2048 条；重启或淘汰后旧 URL 失效，需要重新发起对话。
  原始签名 URL 的编码及查询字符串保持不变，`.mp3` 扩展名保留，以维持固件的预取分支。
- 流式转发支持 Range/206、HTTP 重定向和压缩原始字节；不会先下载完整音频才返回。
- WS Ping/Pong 双向透传，代理不会自动替设备或云端回应心跳。WS 限速也会延迟下行心跳。
- 上行限速在完整 WS 消息转发前等待，按有效载荷字节计速；上行心跳会排在先到的语音数据后。
  状态接口显示各方向转发字节数及正在等待的消息类型，不记录消息正文。
  代理和 TCP 接收缓冲可能先接收设备数据，因此不能把云端收到得慢等同于设备发送立即阻塞。
- 这是应用层供数控制。TCP、固件和 MP3 预取缓冲会延迟可听见的停顿；它不能模拟射频干扰、
  Wi-Fi 驱动中断或真实丢包重传，也不能证明原现场故障已经复现。
- OTA、音乐、图片等其它 URL 不会统一经过该代理。代理日志不记录 token、原始签名 URL 或对话正文。

## 验证

```sh
tmp/stream-proxy-venv/bin/python -m unittest discover -s tools/stream_proxy -v
```

测试启动本机假上游和代理，覆盖鉴权透传、签名 URL、音频字节、Range、URL 改写、
真实 WS 心跳往返、限速与停顿、音频暂停时 WS 独立通信，以及客户端退出后的资源释放。
