# Pet Monitor

[English](README.md) | 中文

家用摄像头通过 RTSP 接入。程序在 RK3588 上拉流、硬解码，并用 NPU 做猫检测。规则成立时，把画了框的 JPEG 写到本地，再把同一张图发出去。

每路相机一条线程，各用各的模型和置信度。邮件在另一条线程里发出。`SIGINT` 或 `SIGTERM` 结束进程。

客厅相机的一帧。绿框和 0.91 是程序画上去的。

![客厅里的猫，框上标着 0.91](assets/demo.jpg)

## 功能

- 每路相机一条线程。流断了，由这一条线程再次打开。
- 默认猫模型是 [Catto](https://github.com/VioletEqz/Catto)，一份在猫数据上训练的 YOLOv5s。本程序加载它的 RKNN 导出 `models/Catto.rknn`（FP16，640×640，单个输出已经是框和分数）。
- 两条规则，成立一条即可。全画面有两只及以上的猫，或者检测区域内有一只猫。
- 一张图发出去之后，这一路在 `cooldown_sec` 内不再发。
- 判断和后续执行是两个函数指针。换产品时换这两个函数，拉流、解码、推理的循环留在原地。
- `PM_PLATFORM=stub` 在没有芯片的机器上编译同一套接口，用来跑测试。

## 快速开始

板子上需要 MPP、librga、RKNN、FFmpeg（`libavformat`、`libavcodec`、`libavutil`）和 OpenSSL。`rknn_api.h` 随仓库放在 `src/plt/rk3588/include`，和 1.5.2 的运行时配套。MPP 和 librga 的头文件目录指到本机的：

```sh
cmake -S . -B build -DPM_PLATFORM=rk3588 \
  -DPM_MPP_INCLUDE=/usr/include/rockchip \
  -DPM_RGA_INCLUDE=/usr/include/rga
cmake --build build --target pet-monitor
./build/pet-monitor conf/pet-monitor.ini
```

两个头文件目录都已设置时，`make` 做同样的配置和编译。Makefile 里的缺省值是 `/usr/include/rockchip` 和 `/usr/include/rga`。

不带参数时读 `conf/pet-monitor.ini`。复制这份样例，把真实的相机地址和发信账号写进自己的 ini，不要提交。`conf/local.ini` 已经在忽略列表里。样例里 `[email] enable` 关闭，账号是空的。

`[base] dir` 是路径根。模型路径和存图目录写成相对路径时，接到这个根后面。样例根目录是 `/opt/pet-monitor`，猫模型就是 `/opt/pet-monitor/models/Catto.rknn`。训练代码和 `.pt` 权重在 [VioletEqz/Catto](https://github.com/VioletEqz/Catto)。检测和追踪加载 `models/yolov5s-640-640.rknn`，只留下猫这一类。

没有芯片时：

```sh
cmake -S . -B build -DPM_PLATFORM=stub
cmake --build build
ctest --test-dir build --output-on-failure
```

`stub` 的 `plt_init` 会失败，这是故意的。它用来编译接口和跑测试，不能拉实机流。`pet-monitor` 只在 `rk3588` 下生成。

## 配置

完整样例是 `conf/pet-monitor.ini`。里面的地址是占位。

| 段 | 作用 |
| --- | --- |
| `[base]` | `dir`，相对路径的根；`log_file`，写了才把日志追加进这个文件；`log_dir`，可选日志目录；设置了就优先于 log_file 的父目录；`log_keep_days`，保留多少天的日志（0 表示默认 / 不清理，如样例）；`log_max_bytes`，最大日志总大小（0 表示默认 / 无限制，如样例）。 |
| `[camera]` | 各路共用的 `timeout_ms` 和 `transport`（`tcp` 或 `udp`）。 |
| `[camera.<名字>]` | 一路相机：`url`（`rtsp://`）、`place`、`algo`、`score_min`，可选 `roi`。 |
| `[algo]` | 模型路径、缺省分数、`nms_iou`、队列深度、NPU 设备号。 |
| `[media]` | 存图用的 `jpeg_quality`、`draw_box`、`draw_score`，以及以后录像会用到的编码项。 |
| `[event]` | 停留、留图、两只猫、冷却，以及 `shot_dir`。 |
| `[email]` | SMTP。`enable` 为真，并且 `host`、`from`、`to` 都有值，才会发信。 |

`draw_box` 为真才在出图上画框，`draw_score` 为真才把置信度叠在框旁。没写时都为真。`place` 取 `eat`、`litter`、`living`、`客厅`、`balcony`、`阳台`。`algo` 取 `detect`、`track`、`recognize`、`cat`，缺省是 `cat`。`roi` 写成 `x,y,w,h`，单位是原图像素。最多八路，按文件里的顺序。

## 分层

`base` 站在栈的旁边，盒子里的每一层都可以用它。盒子里从上到下是 `net`、`app`、并排的 `media` 和 `algo`，最底下是 `plt`。这里的箭头从上一层指向它下面的那一层。哪一路地址进哪个解码器、挂哪个模型、用哪条规则、信发给谁，只在 `app` 里写。下层返回状态码，或调用上层登记过的函数。

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '14px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'lineColor': '#1f2328', 'textColor': '#1f2328'}, 'flowchart': {'useMaxWidth': false, 'nodeSpacing': 16, 'rankSpacing': 22, 'padding': 8, 'wrappingWidth': 120}}}%%
flowchart LR
  base["base"]
  subgraph stack[" "]
    direction TB
    net["net"]
    app["app"]
    net --> app
    media["media"]
    algo["algo"]
    app --> media
    app --> algo
    plt["plt"]
    media --> plt
    algo --> plt
  end
  base --> stack
  classDef box fill:#ffffff,stroke:#1f2328,color:#1f2328,stroke-width:1.5px
  class base,net,app,media,algo,plt box
  style stack fill:#ffffff,stroke:#1f2328,stroke-width:1.5px
```

源码里，`app` 调用 `net`。`algo` 调用 `media`，`media` 再调用 `plt`。芯片 SDK 的头文件在 `src/plt/rk3588`。`PM_PLATFORM` 选择 `stub` 或 `rk3588`。换芯片时在 `src/plt` 下加一个目录，`src/plt/include/plt` 里的头文件保持不动。

下面的箭头是库的链接关系。

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'lineColor': '#59636e', 'textColor': '#1f2328'}, 'flowchart': {'useMaxWidth': false, 'nodeSpacing': 12, 'rankSpacing': 28, 'padding': 4}}}%%
flowchart TB
  app["app · 线程、规则、邮件"]
  net["net · RTSP"]
  algo["algo · 模型与框"]
  media["media · 解码、图像、NPU"]
  plt["plt · 芯片"]
  base["base · 图像、状态、ini"]
  app --> net
  app --> algo
  app --> media
  net --> base
  algo --> media
  media --> plt
  plt --> base
  classDef plain fill:#f6f8fa,stroke:#d0d7de,color:#1f2328
  classDef seam fill:#ddf4ff,stroke:#0969da,color:#1f2328
  class net,algo,media,plt,base plain
  class app seam
```

图像过库时是 `BaseImage`。平台交出来的像素是 NV12 或 RGB888。

| 库 | 目录 | 作用 |
| --- | --- | --- |
| `base` | `src/base` | `BaseStatus`、`BaseImage`、ini 读取。每一层都可以用。 |
| `plt` | `src/plt` | 芯片 IP 的一套 C 接口：内存、解码、二维、JPEG、编码、一次 NPU 推理。`stub` 或 `rk3588`。 |
| `media` | `src/media` | 缓冲、解码、缩放和转色、画框、JPEG、`media_npu_run`。这里不做检测后处理。 |
| `net` | `src/net` | 一路 RTSP，交出一帧 Annex B。FFmpeg 的类型留在这个库里面。 |
| `algo` | `src/algo` | 一个句柄、一条队列，最多四种算法。内置检测、追踪、识别、猫检测。外部插件导出 `algo_module`，用 `algo_load` 装入。 |
| `app` | `src/app` | 读 ini，每路一条线程，判断，执行，发信。`pet-monitor` 调用 `app_run`。 |

`libapp` 是静态库。公开头文件是 C。C++11 用在两处：RK3588 平台层，因为 librga 的头文件带 C++ 默认参数；发信，它链接 OpenSSL。

## 智能

一个句柄最多跑四种算法。工作线程不按种类号分支。它调用 `AlgoModule` 上的 `preprocess`、`infer`、`postprocess`，再回调。检测、追踪、识别、猫检测（`0` 到 `3`）在库第一次被用到时自己登记。再加一种，填的是同一张表。队列、优先级、串行还是并行，都留在 `algo.c`。

新种类是这四个以外的正整数，外加名字、1 到 4096 字节的 `result_size`，以及那五个函数。`side` 可空。头、私有数据、码流、音频走它。表里最多 16 种。同一种类登记两次会失败。

```c
static const AlgoModule g_mod =
{
    80,
    "pose",
    (int)sizeof(PoseResult),
    PoseOpen,
    PoseClose,
    PosePre,
    PoseInfer,
    PosePost,
    NULL
};

const AlgoModule *algo_module(void)
{
    return &g_mod;
}
```

编成共享库。`algo_load` 查找 `algo_module`。`algo_register` 把同一份结构放进表里，不经过 `dlopen`。`tests/algo_probe.c` 就是这个形状，种类号是 `80`。

在句柄上先挂模型，再登记回调。没有回调的那一路不跑。`algo_add` 在队列里还有包或正在跑时失败，最多挂四种。`algo_set_config` 存一小段字节，每次回调原样带上。

```c
algo_load("libpose.so");
algo_open(&param, &ai);
algo_add(ai, 80, "models/pose.rknn");
algo_set_callback(ai, 80, OnPose, user);
algo_input(ai, &in);
```

`algo_input` 在这一包入队后返回。队列满返回 `BASE_AGAIN`，这一包没有收下。句柄上一个回调都没有，返回失败，这一包不进队列。帧、旁路数据和 `tag` 要保持到这次送入的回调都返回。回调发生在工作线程或并行线程里，里面不能调用 `algo_close`。

帧走那三步。三步都成功是 `DATA` 回调，`buf` 是这种算法自己的结果。任一步失败是 `STATUS` 回调。不是帧的包不跑模型，有 `side` 就调用它，再以 `STATUS` 把原文字节交回去。

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'lineColor': '#59636e', 'textColor': '#1f2328'}, 'flowchart': {'useMaxWidth': false, 'nodeSpacing': 10, 'rankSpacing': 16, 'padding': 2}}}%%
flowchart TD
  load["algo_load 或 algo_register"] --> table["一张表，16 种"]
  table --> add["algo_add，最多 4 种"]
  add --> cb["algo_set_callback"]
  cb --> feed["algo_input"]
  feed --> gate{"有回调，且队列有空位？"}
  gate -->|没有回调| fail["返回失败"]
  gate -->|已满| again["返回 BASE_AGAIN"]
  gate -->|收下| queue["入队，优先级大的先出"]
  queue --> worker["工作线程取出一包"]
  worker --> kind{"是帧？"}
  kind -->|是| mode["按计划，或串行，或并行"]
  mode --> step["preprocess、infer、postprocess"]
  step --> done{"三步都成功？"}
  done -->|是| data["DATA 回调"]
  done -->|否| bad["STATUS 回调"]
  kind -->|头、私有数据、码流、音频| side["有 side 就调用"]
  side --> echo["STATUS 回调，字节不变"]
  classDef plain fill:#f6f8fa,stroke:#d0d7de,color:#1f2328
  classDef ask fill:#ddf4ff,stroke:#0969da,color:#1f2328
  classDef go fill:#dafbe1,stroke:#1a7f37,color:#1f2328
  classDef stop fill:#ffebe9,stroke:#cf222e,color:#1f2328
  class load,table,add,cb,feed,queue,worker,mode,step,side plain
  class gate,kind,done ask
  class data,echo go
  class fail,again,bad stop
```

没有计划时，一帧会跑每个已经挂上并且有回调的算法。`ALGO_EXEC_SERIAL` 按挂上的顺序，`ALGO_EXEC_PARALLEL` 同时跑。`algo_set_plan` 给出分组。组与组同时跑。组内按计划的顺序，从第二步起模块可以用 `bind` 收下上一步的结果，再做 `preprocess`。某一步失败，这一组后面的步骤不再跑。传入空计划就回到 `exec`。

装上一个插件，再跑一帧：

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'primaryColor': '#f6f8fa', 'primaryTextColor': '#1f2328', 'primaryBorderColor': '#d0d7de', 'lineColor': '#59636e', 'textColor': '#1f2328', 'actorBkg': '#f6f8fa', 'actorBorder': '#d0d7de', 'actorTextColor': '#1f2328', 'actorLineColor': '#d0d7de', 'signalColor': '#1f2328', 'signalTextColor': '#1f2328', 'noteBkgColor': '#fff8c5', 'noteBorderColor': '#d4a72c', 'noteTextColor': '#1f2328', 'labelBoxBkgColor': '#ddf4ff', 'labelBoxBorderColor': '#54aeff', 'labelTextColor': '#1f2328'}, 'sequence': {'useMaxWidth': false, 'mirrorActors': false, 'actorMargin': 16, 'width': 72, 'height': 20, 'messageMargin': 12, 'diagramMarginX': 4, 'diagramMarginY': 2, 'actorFontSize': 12, 'messageFontSize': 12, 'noteFontSize': 12}}}%%
sequenceDiagram
  participant Caller as 调用方
  participant Algo as algo
  participant Mod as AlgoModule
  Caller->>Algo: algo_load
  Algo->>Mod: algo_module
  Caller->>Algo: algo_open
  Caller->>Algo: algo_add
  Mod-->>Algo: open
  Caller->>Algo: algo_set_callback
  Caller->>Algo: algo_input
  Note over Algo: 入队，然后工作线程取出
  Algo->>Mod: preprocess
  Algo->>Mod: infer
  Algo->>Mod: postprocess
  Algo-->>Caller: DATA 回调
```

组内串行放在同一组里，顺序写在计划中。第二步先 `bind` 收下第一步的结果，再跑自己的三步。某一步失败，这一组后面的步骤不再跑。同一帧上的其他组仍会跑。

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'primaryColor': '#f6f8fa', 'primaryTextColor': '#1f2328', 'primaryBorderColor': '#d0d7de', 'lineColor': '#59636e', 'textColor': '#1f2328', 'actorBkg': '#f6f8fa', 'actorBorder': '#d0d7de', 'actorTextColor': '#1f2328', 'actorLineColor': '#d0d7de', 'signalColor': '#1f2328', 'signalTextColor': '#1f2328', 'noteBkgColor': '#fff8c5', 'noteBorderColor': '#d4a72c', 'noteTextColor': '#1f2328', 'labelBoxBkgColor': '#ddf4ff', 'labelBoxBorderColor': '#54aeff', 'labelTextColor': '#1f2328'}, 'sequence': {'useMaxWidth': false, 'mirrorActors': false, 'actorMargin': 16, 'width': 72, 'height': 20, 'messageMargin': 12, 'diagramMarginX': 4, 'diagramMarginY': 2, 'actorFontSize': 12, 'messageFontSize': 12, 'noteFontSize': 12}}}%%
sequenceDiagram
  participant Caller as 调用方
  participant Algo as algo
  participant First as 第一种
  participant Second as 第二种
  Caller->>Algo: algo_set_plan，同一组
  Caller->>Algo: algo_input
  Note over Algo: 这一组按顺序跑
  Algo->>First: preprocess、infer、postprocess
  Algo-->>Caller: DATA 回调
  Algo->>Second: bind 上一步的结果
  Algo->>Second: preprocess、infer、postprocess
  Algo-->>Caller: DATA 回调
```

猫检测是种类 `3`。`algo_add(ai, ALGO_CAT_DET, "models/Catto.rknn")` 用的是内置模块，不调用 `algo_load`。

## 判断和执行

相机循环是固定的。每一帧解码之后填一份 `AppFact`：单调时钟、全画面的猫数、框中心落在区域内的猫数、这一路相机、检测框。然后调用判断函数。判断函数写出 `AppVerdict`。执行函数按这份结论去做。

`keep` 要求把这一帧画框并编成 JPEG 留下来。`send` 把留下的 JPEG 写盘，并把同一份字节交给邮件队列。`drop` 丢掉更早留下的那张 JPEG。`pair` 让文件名带 `2cats`，否则文件名带 `event`。默认执行先做 `drop`，再做 `keep`，再做 `send`。三个标志各自是一次请求。

```c
static void MyJudge(const AppFact *fact, void *user, AppVerdict *out)
{
    (void)user;
    out->keep = fact->roi_cats > 0;
    out->send = fact->roi_cats > 0;
    out->drop = 0;
    out->pair = 0;
}

int main(int argc, char **argv)
{
    AppRunJudge judge;
    const char *path;

    memset(&judge, 0, sizeof(judge));
    judge.judge = MyJudge;
    app_run_set_judge(&judge);
    path = argc > 1 ? argv[1] : "conf/pet-monitor.ini";
    return app_run(path) == BASE_OK ? 0 : 1;
}
```

在 `app_run` 之前调用 `app_run_set_judge` 和 `app_run_set_act`。传入空指针，或者结构里的函数是空的，就恢复内置实现。

内置判断是 `app_watch_judge`。状态可以按路分开：`open` 返回这一路的状态，`reset` 在每次重新打开流时调用，`kept` 在 JPEG 真正编出来之后调用。内置执行是 `app_act_run`：画框、编码、写文件、交给邮件线程。`AppRunAct.user` 是各路共用的一个指针。`app_watch_test` 用猫的只数和时钟喂判断。`app_act_test` 用一份结论喂执行。

应用层下面是同一件事。`media` 是树上其余代码调用的芯片接口。`algo` 是模型接口：四项内置算法自己登记，另一份网络做成导出 `algo_module` 的共享库。

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'lineColor': '#59636e', 'textColor': '#1f2328'}, 'flowchart': {'useMaxWidth': false, 'nodeSpacing': 10, 'rankSpacing': 18, 'padding': 2}}}%%
flowchart LR
  frame["NV12 帧"] --> fact["AppFact"]
  fact --> judge["AppJudgeFn"]
  judge --> verdict["AppVerdict"]
  verdict --> act["AppActFn"]
  act --> disk["磁盘上的 JPEG"]
  act --> mail["邮件队列"]
  classDef plain fill:#f6f8fa,stroke:#d0d7de,color:#1f2328
  classDef seam fill:#ddf4ff,stroke:#0969da,color:#1f2328
  classDef go fill:#dafbe1,stroke:#1a7f37,color:#1f2328
  class frame,fact,verdict plain
  class judge,act seam
  class disk,mail go
```

## 默认规则

检测在整幅画面上做，检出的框都保留。检测区域只参与一只猫那条规则。框的中心落在 `roi` 里才算。没写 `roi` 时，这一条看整幅画面。

两条计时互不相消。

- 全画面同时有两只及以上的猫，并且连续满 `pair_sec`（缺省 3 秒）。留下当前这一帧并发出，文件名带 `2cats`。中间掉成一只或没有，只清这条计时。
- 检测区域内有一只猫。出现满 `shot_sec`（缺省 10 秒）留下那一帧，连续停留满 `present_sec`（缺省 20 秒）再发出，文件名带 `event`。区域内这一拍没有猫，这条计时清掉，已留的图也丢掉。

任意一种发出去之后，这一路进入冷却，`cooldown_sec`（缺省 600 秒）内不再发。冷却结束从那一拍重新计。

文件名是 `<相机名>_event_<年月日>_<时分秒>.jpg` 或 `<相机名>_2cats_<年月日>_<时分秒>.jpg`。时间用东八区。目录是 `[event] shot_dir`。

## 一帧的路径

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'fontSize': '12px', 'fontFamily': '-apple-system, BlinkMacSystemFont, Segoe UI, Helvetica, Arial, sans-serif', 'background': '#ffffff', 'primaryColor': '#f6f8fa', 'primaryTextColor': '#1f2328', 'primaryBorderColor': '#d0d7de', 'lineColor': '#59636e', 'textColor': '#1f2328', 'actorBkg': '#f6f8fa', 'actorBorder': '#d0d7de', 'actorTextColor': '#1f2328', 'actorLineColor': '#d0d7de', 'signalColor': '#1f2328', 'signalTextColor': '#1f2328', 'noteBkgColor': '#fff8c5', 'noteBorderColor': '#d4a72c', 'noteTextColor': '#1f2328', 'labelBoxBkgColor': '#ddf4ff', 'labelBoxBorderColor': '#54aeff', 'labelTextColor': '#1f2328'}, 'sequence': {'useMaxWidth': false, 'mirrorActors': false, 'actorMargin': 16, 'width': 72, 'height': 20, 'messageMargin': 12, 'diagramMarginX': 4, 'diagramMarginY': 2, 'actorFontSize': 12, 'messageFontSize': 12, 'noteFontSize': 12}}}%%
sequenceDiagram
  participant Cam as 摄像头
  participant Net as net
  participant App as app
  participant Media as media
  participant Algo as algo
  participant Mail as 邮件线程
  Cam->>Net: RTSP
  Net->>App: Annex B
  App->>Media: 解码
  Media->>App: NV12
  App->>Algo: 帧，以及这一路的模型
  Algo->>App: 框
  App->>App: 先判断，再执行
  App->>Mail: JPEG，结论要求发出时
```

一次读取失败就结束这一轮。相机线程大约等两秒，再打开同一个地址。重连写在相机线程里。停止时，`net_close` 打断正在进行的那一次读。

## 测试

`PM_PLATFORM=stub`，然后 `ctest --test-dir build --output-on-failure`。

`app_watch_test` 和 `app_act_test` 在两种平台上都会编出来，分别覆盖停留计时和默认执行。在 RK3588 上，`algo_cat_demo` 用一张 JPEG 走一遍猫模型：

```sh
./build/algo_cat_demo path/to/cat.jpg models/Catto.rknn
```

## 现状与后续

这个仓库是一套框架，先把猫检测这条需求做完。录像、封装留在以后的项目里。

- 每路相机一条线程，拉流、解码、推理串在一起。业务再加进去，慢的那一步会堵住这一路。更大的项目把这三步分到各自的线程，这件事也和性能管理绑在一起。
- 线程没有名称、心跳和看门狗；当安装崩溃处理程序时，崩溃（SIGSEGV、SIGABRT、SIGFPE、SIGILL、SIGBUS）会将回溯堆栈写入stderr和日志目录中的crash.log。
- 内嵌的 comm-log（third_party/comm-log）已经提供独立的日志线程，仍然没有统计计数。
- 还没有事件录像，录像相关的功能都没做。

## 许可

本项目以 [MIT](LICENSE) 协议发布。

## 碎碎念

这个项目暂时到这里，后面想到什么再补。它总体是个框架，业务在 app 层里组合，算法当成插件插进去。我自己觉得这样扩展性够用。大家有想法可以联系我。
