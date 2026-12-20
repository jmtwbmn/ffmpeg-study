# ffmpeg-study

音视频方向的学习与项目仓库，记录从 FFmpeg 基础、播放器开发到流媒体协议与 Linux 网络编程的完整演进。开发环境：Ubuntu、g++（C++17）、FFmpeg、SDL2、CMake。

## 主线项目

### 1. FFmpeg + SDL2 音视频播放器（`code/PlayerProject`）

本地文件与 RTMP 直播流播放：解复用、音视频解码、音画同步、Seek、暂停/继续、进度条拖动。

![播放器运行演示](code/PlayerProject/docs/images/demo.gif)

![播放器运行截图](code/PlayerProject/docs/images/screenshot.jpg)

设计与排查记录见 `code/PlayerProject/docs/`（架构与线程分工、音画同步、问题排查、构建与运行）。

- `Player` 负责 demux 线程与状态控制，`Decoder` 封装解码，`AudioPlayer` / `VideoRenderer` 负责 SDL 输出，模块间用自写 `ThreadSafeQueue` 通信
- FFmpeg/SDL 资源用 `unique_ptr` + 自定义 deleter 做 RAII 管理（`FFmpegPtr.h`）
- `push_stream` 是配套推流工具：读本地文件、转换时间基、按真实时间节奏推 RTMP 到 MediaMTX

构建：

```bash
cmake -S code/PlayerProject -B build
cmake --build build
./build/PlayerProject <文件或URL>
./build/push_stream <输入文件> <rtmp://推流地址>
```

### 2. epoll TCP 服务器（`code/net_study`）

从阻塞单连接逐步迭代到 epoll ET 多客户端转发服务器（`history/tcp_server_v0.cpp` → `tcp_server_v6.cpp`，v6 为当前最终版，v0~v5 为迭代轨迹）：非阻塞 socket、ET 双循环读到 EAGAIN、发送队列与 EPOLLOUT 水位线、多客户端广播与背压清理。演进过程见 `note/学习笔记.md`。

同目录还有：`thread_pool.cpp` 线程池（1000 个 1ms 任务：1 线程约 1520ms，4 线程约 381ms，ThreadSanitizer 无报告）、`rtmp_chunk.cpp` RTMP Chunk 拆包器（fmt 0~3、扩展 csid、扩展时间戳、分块拼包、Set Chunk Size）、零拷贝/Nagle/并发计数器/共享队列等小实验（`experiments/`），并发笔记见 `note/并发编程笔记.md`。

## 目录说明

| 目录 | 内容 |
| --- | --- |
| `code/PlayerProject` | 主线播放器 + 推流工具 |
| `code/net_study` | epoll 服务器迭代、线程池、RTMP 拆包器与并发实验 |
| `learning/` | 早期单文件实验：音视频解码、SDL 基础等，展示演进过程 |
| `note/` | 学习笔记：音画同步复盘、流媒体协议总纲、RTMP Chunk 复习等 |

## 说明

- 仓库操作在 Linux 环境进行；`.gitattributes` 固定 LF 行尾，避免 Windows 侧 autocrlf 造成假修改。
- 未完成的重写版与草稿保存在本地归档，不入库。
