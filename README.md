# ESP32-S3 环境节点、生理节点与触摸网关

圆屏网关、环境节点和生理节点使用 16 MB Flash、UART0（115200 波特）和 ESP-NOW。开发环境锁定在 nix/flake.lock，使用 ./dev 进入 ESP-IDF 5.5.2，无需全局安装 Python 或工具链。

常规完整镜像命名为 `esp32s3-角色-屏幕[-采集模式].bin`。角色为 environment、physio 或 gateway，屏幕为 lcd，采集模式为 real 或 demo，仅环境节点使用。

## 快速使用

执行 `./firmware help` 查看固件名称与命令。
默认固件均启用圆屏。gateway 是圆屏网关，demo 是圆屏演示采集，env 是圆屏真实环境采集，physio 是联网生理节点，max30102 是独立光学测试。

```bash
./firmware build all
./firmware build gateway
./firmware flash gateway /dev/ttyACM0
```

串口号仅为示例，烧录前用 `ls -l /dev/serial/by-id/` 核对设备。

## 接线

| 固件 | 供电与连接 |
| --- | --- |
| `gateway` 圆屏网关 | 用 USB 数据线连接电脑供电和烧录。LCD、触摸均为板载，通过 ESP-NOW 接收节点数据。 |
| `demo` 圆屏演示采集 | 用 USB 数据线连接电脑供电和烧录。固件生成模拟数据，无需外接 MAX30105。 |
| `env` 圆屏真实采集 | 用 USB 数据线连接电脑，再按下表接 MAX30105 模块。 |
| `physio` 联网生理节点 | MAX30102 和 AD8232，见下表。 |
| `max30102` 独立测试 | 仅接 MAX30102，不连接网关。 |

### 联网生理节点 physio

`physio` 同时运行 MAX30102 与 AD8232，使用现有 ESP-NOW 网关。`max30102` 仍是独立测试固件。以下分配仅涉及两个外接传感器，圆屏仍用板载 SPI 引脚。

| 模块 | 信号 | ESP32-S3 连接 |
| --- | --- | --- |
| MAX30102 | SDA / SCL | GPIO15 / GPIO16，100 kHz，地址 0x57 |
| MAX30102 | VIN / GND | 按模块规格供电，支持 3.3 V 的模块可接 3V3，GND 共地，INT 留空 |
| AD8232 | OUTPUT | GPIO17，ADC2_CH6，12 位原始计数 |
| AD8232 | LO+ / LO− | GPIO18 / GPIO21，直流脱落检测，高电平表示脱落 |
| AD8232 | 3.3V / GND | 3V3 / GND |
| AD8232 | SDN | 保持高电平，模块已有上拉时无需外接，否则接 3V3 |

GPIO33 留空。断电接线，用心电模拟器调试。开发板、USB 和普通模块不提供患者隔离，勿把电极直接接到人体。参考 [ADI 安全说明](https://www.analog.com/media/en/technical-documentation/user-guides/ad8232-evalz_ug-514.pdf) 和 [AD8232 数据手册](https://www.analog.com/media/en/technical-documentation/data-sheets/ad8232.pdf)。

```bash
./firmware build physio
./firmware build gateway
./firmware flash physio <生理节点串口>
./firmware flash gateway <网关串口>
```

1. 在网关节点列表批准“生理监测”。同一 MAC 若曾授权为环境节点，网关收到新角色申请时会在列表标黄“换型”。点开核对 MAC 和申请角色，撤销旧授权，等下一次 HELLO 更新为“生理监测”后重新批准。连续 5 秒未收到冲突申请时提示消失，原授权保持不变。无线数据未加密，仅限受控测试。
2. 节点本机显示估算血氧、心率、RED、IR、ECG 最新原始计数和连接状态。联网模式心率仅由 AD8232 心电峰间距估算，脱落或失效时不回退至光学心率。MAX30102 用于血氧估算，光学周期只用于血氧计算和信号质量检查。MAX30102 通信失败时光学数据留空，心电与无线任务继续。
3. 网关点生理节点查看心率和估算血氧，再点“原始数据”查看光学原始计数与最近约 1.5 秒心电。AD8232 需要实际接入，模拟输入悬空时 ADC 计数没有意义。LO 任一路连续高约 0.5 秒上报电极脱落，两路持续低约 0.5 秒解除。网关汇总并下发报警。
4. 心电目标采样率 100 Hz。GPIO17 与 Wi-Fi 共用 ADC2，使用 [ESP-IDF 单次采样](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/adc/adc_oneshot.html)，读取失败和电极脱落时波形留空。数据仅供调试。

### 生理节点本地串口看板

使用 `ls -l /dev/serial/by-id/` 确认生理节点串口，关闭其他串口监视器。在仓库根目录执行以下命令（按实际串口替换）。

```bash
./dev -c python tools/serial_view.py /dev/ttyACM3
```

浏览器访问 [本地实时看板](http://127.0.0.1:8765/)。看板读取 `physio` 固件的 115200 波特日志，约 20 Hz，显示 ECG 波形、由 ECG 估算的心率、由 MAX30102 光学信号估算的血氧、网关和电极状态。心率检测使用单导联 ADC 波形，血氧仍使用红光/红外光学数据；两者都仅供调试，不用于医疗判断。完整 100 Hz 心电点仅在无线扩展帧中。串口 tx、wave 和 paired 为本次启动以来链路层发送成功的生理帧数、原始帧数和同时含有效心率及血氧的生理帧数。网关应用层不逐帧 ACK，请在生理节点详情页核对显示。暂停只冻结页面，后台保留最近 60 秒。导出 CSV 仅保存所选时间窗，空字段代表缺测。服务仅监听本机回环地址，按 Ctrl+C 停止并释放串口，烧录前请停止服务。

### MAX30105 模块接到真实采集节点

| MAX30105 模块引脚 | 微雪 ESP32-S3-Touch-LCD-1.28 |
| --- | --- |
| SDA | 外接排针 GPIO15 |
| SCL | 外接排针 GPIO16 |
| GND | GND |
| VIN / VCC | 接模块规格要求的电源。仅在模块支持 3.3 V 供电时接 3V3。 |
| INT | 留空，驱动通过 I²C 轮询 FIFO。 |

SDA、SCL 在 ESP32-S3 一侧应上拉到 3.3 V。模块端上拉电压取决于模块设计，若为 5 V，使用带电平转换的接口。外接传感器使用 GPIO15/16，板载触摸保留 GPIO6/7。默认 I²C 地址为 `0x57`，速率为 400 kHz。接线后使用 `./firmware flash env <串口>` 烧录真实采集固件。

## MAX30102 独立测试

测试镜像为 `release/esp32s3-max30102-test.bin`，也可用以下命令生成和烧录。串口按实际设备替换。

```bash
./firmware build max30102
./firmware flash max30102 /dev/ttyACM0
./firmware max30102 -p /dev/ttyACM0 monitor
```

沿用上表 GPIO15（SDA）、GPIO16（SCL）、GND，INT 留空。断电换模块，按丝印核对针序、供电和上拉电压，不能只看插头方向。使用 I²C 七位地址 0x57，100 kHz。physio 和 max30102 均启用内部弱上拉辅助，仍建议按模块电路配置合适的外部上拉。若空闲时 SDA 或 SCL 为低则不采信应答，复位重试。测试固件不使用外部 RAM，不注册网关，不触发烟雾报警。

- 串口 115200，启动输出 PART_ID（期望 0x15，不能单凭此值区分 MAX30102 与 MAX30105）。100 Hz CSV 列为 `sample,red,ir,spo2_est,bpm`，后两列为 0 表示无有效估算。RED 和 IR 是两路 18 位 ADC 原始值。
- 圆屏上方为估算血氧百分比，下方显示心率、RED 和 IR。轻放指尖保持静止至少 6 秒。WAIT 表示等待稳定信号，LOW 表示红外信号弱，CLIP 表示饱和，I2C ERR 表示读取失败。原始值有效时持续显示，估算不可用时显示短横线。
- 采用 5 秒窗口，约每 0.4 秒更新。平滑红外差分信号后做归一化自相关，首次读数及大幅跳变需要两个连续窗口确认。血氧按估计周期分段，对两个通道同时去漂移，检查相关性、脉动强度和跨周期一致性，再以比值中位数估算。方法参考 [RF MAX30102](https://github.com/aromring/MAX30102_by_RF/blob/master/algorithm_by_RF.cpp) 与 [MAXREFDES117 开源实现](https://github.com/sparkfun/SparkFun_MAX3010x_Sensor_Library/blob/master/src/spo2_algorithm.cpp)。采用 [ADI 示例拟合公式](https://support.analog.com/zh-CN/knowledgebase/article/KA-06685)，没有针对当前模块和光路标定。SPO2 EST 仅供调试，不可用于医疗判断。
- 启动和每次重试时先复位 I²C 总线并探测 0x57。正常应看到 `idle SDA=1 SCL=1; probe 0x57: ESP_OK`。ESP_ERR_NOT_FOUND 表示地址未应答，ESP_ERR_TIMEOUT 或空闲电平持续为 0 时检查供电、接触和上拉。驱动会检查模式寄存器，并在 FIFO 溢出或 1 秒无数据后重新初始化。寄存器及 FIFO 布局参见 [MAX30102 数据手册](https://www.analog.com/media/en/technical-documentation/data-sheets/max30102.pdf)。

## 演示模式

在 Particle monitor 中使用 CONFIG_PARTICLE_DEMO 控制环境固件的数据源。默认关闭，sdkconfig.demo 为独立的 demo 构建启用此项。env 使用 sdkconfig.screen，demo 使用 build/lcd-demo.config，gateway 使用 sdkconfig.gateway。各配置可通过 ./firmware 对应角色 menuconfig 单独调整。已有配置优先于默认值。

演示版跳过 MAX30105 和 I²C 初始化，每 20 ms 生成两组带小幅波动的红光、红外、绿光模拟计数。每 30 秒循环一次，包含平稳、上升、平台和回落。节点每秒发送约 5 组，界面显示“环境演示”，网关串口 source 列为 DEMO。演示值不代表实测数据、烟雾浓度或消防报警。

## 相对烟雾指数

环境节点在 components/smoke/smoke_index.c 中计算。每次启动或采集重启时，应在清洁空气中采集 2 秒（200 组）作为基线 B。B 是红光、红外、绿光之和的平均值。之后每 20 组得到一个新均值 S，指数为 25 × (S − B) / B，四舍五入并限制在 0 到 100。零基线不输出指数。与一秒前相比，变化达到 2 点时显示上升或下降，否则显示平稳。指数是实验性的相对光学变化，未做质量浓度或报警标定。启动时已有烟雾或遮挡会影响基线。

## 真实采集

真实采集固件仅使用内部 RAM，保留圆屏驱动。已有 sdkconfig.screen 的工程请在 menuconfig 中关闭 CONFIG_SPIRAM 后重新编译，以免四线 PSRAM 初始化失败导致节点无法启动。网关仍需四线 PSRAM。

可在 Particle monitor 中调整 MAX30105 的 I²C 引脚。smoke 组件独占 I²C0，smoke_init 分配资源，smoke_restart 配置 100 Hz 三通道采集，smoke_read 每批读取最多 16 组，smoke_deinit 释放资源。通信失败或 FIFO 溢出后等待 2 秒重试。

smoke_sensor 任务负责采集，smoke_events 输出 CSV 并投递最新数据，espnow_io 负责无线注册和发送。真实数据是 18 位原始 ADC 计数。网关串口 source 列为 MAX30105，valid=0 时通道值无效。传感器离线与节点离线独立判定。

## ESP-NOW 通信协议

网关接收环境和生理数据，集中审批注册、汇总报警并向在线节点逐一单播。采集节点之间无需直接通信。

### 无线配置与节点标识

双方使用 Wi-Fi STA 接口，信道由 `CONFIG_PARTICLE_CHANNEL` 设置（默认 1，范围 1～11）。发送前添加广播或单播 Peer。首次注册需人工批准。无线通信未加密，MAC 过滤不提供身份认证。

| 标识 | 值 | 角色 |
| --- | --- | --- |
| NODE_GATEWAY | `0x00` | C 组网关 |
| NODE_PHYSIO | `0x01` | A 组生理节点 |
| NODE_ENV | `0x02` | B 组环境节点 |
| NODE_ALL | `0xFF` | 预留逻辑广播地址 |

节点 ID 表示角色，同类设备由发送方 MAC 区分。网关最多登记 12 个 MAC（含待审）。授权的 MAC、角色和烟雾阈值存入 NVS，重启后仍保留。待审记录只在 RAM 中，表满时可回收过期的待审记录。

### 控制帧布局

消息定义见 [procotol.h](main/procotol.h)，完整帧见 [wire.h](main/wire.h)。下文偏移从 ESP-NOW 应用数据的第 0 字节起算。多字节值采用小端序，结构体按 ESP32-S3 自然对齐。发送前将整帧清零，保留填充字节。直接发送结构体时请检查 `sizeof(FrameHeader) == 8`，紧凑排列会导致偏移错误。

| 偏移 | 字段 | 类型 | 说明 |
| --- | --- | --- | --- |
| 0 | src_id | uint8_t | 发送方角色 |
| 1 | dst_id | uint8_t | 接收方角色 |
| 2 | type | uint8_t | 消息类型 |
| 3 | 填充 | 1 字节 | 发送时置零 |
| 4～5 | seq | uint16_t | 请求序号，按 16 位递增回绕 |
| 6 | len | uint8_t | 载荷字节数，含载荷内部填充，不含帧头 |
| 7 | 填充 | 1 字节 | 发送时置零 |

| 消息 | type | 方向 | len | 总字节数 | 载荷在完整帧中的偏移 |
| --- | --- | --- | --- | --- | --- |
| MSG_HELLO | `0x01` | 节点 → 网关 | 0 | 8 | 无 |
| MSG_HEARTBEAT | `0x02` | 节点 → 网关 | 8 | 16 | 8～11 为 uptime（uint32_t，毫秒），12 为 status（当前发 0），13～15 为填充 |
| MSG_ACK | `0x30` | 双向 | 4 | 12 | 8～9 为请求 seq，10 为请求 type，11 为 result（0 表示成功） |

### 注册、保活与重连

附近有多台网关时，可在环境节点的 `CONFIG_PARTICLE_GATEWAY_MAC` 填写目标网关 STA MAC（例如 `7c:4f:ad:9b:c1:10`）。HELLO 仍广播，节点只接受指定地址的注册 ACK。默认留空时接受首个有效响应。

1. 未注册时每秒向 `FF:FF:FF:FF:FF:FF` 广播 HELLO，帧内 `dst_id` 仍填 `0x00`。网关按来源 MAC 和角色检查授权。待审期间不回复，批准后在下一次 HELLO 时单播 ACK。ACK 的帧头和载荷均回填请求序号。
2. 节点检查 ACK 总长、帧头类型、载荷长度、源和目的角色以及 result。仅接受当前请求发出后 1000 ms 内、载荷序号和类型均匹配的成功 ACK。注册成功后保存 ACK 来源 MAC 并添加为单播 Peer。
3. 在线节点每秒向网关单播 HEARTBEAT，只接受已绑定网关的心跳 ACK。连续 3000 ms 未收到有效 ACK，删除网关 Peer，重新广播注册。ESP-NOW 发送回调不能代替应用层 ACK。
4. 网关仅处理已登记且在线、角色匹配的节点心跳。距上次有效 HELLO 或 HEARTBEAT 达 3000 ms 时标记离线并删除 Peer。采集数据不会刷新心跳时间，离线节点必须重新注册。

以下十六进制样例可用于 A 组联调。注册序号为 1，心跳序号为 2，运行时间为 1000 ms。竖线仅分隔帧头和载荷。

```text
HELLO          01 00 01 00 01 00 00 00
ACK(HELLO)     00 01 30 00 01 00 04 00 | 01 00 01 00
HEARTBEAT      01 00 02 00 02 00 08 00 | E8 03 00 00 00 00 00 00
ACK(HEARTBEAT) 00 01 30 00 02 00 04 00 | 02 00 02 00
```

实现参考 [radio.c](main/radio.c)、[telemetry.c](main/telemetry.c) 和 [gateway.c](main/gateway.c)。复用环境节点代码时，发送源角色和 ACK 目的角色检查都要改为 `NODE_PHYSIO`。

### 环境采集帧（已实现）

环境节点注册后约每秒发送 5 组数据。每组包括光学扩展帧和标准 `MSG_ENV`（`0x11`），均不返回采集 ACK。

标准帧共 28 字节，`src_id=0x02`、`dst_id=0x00`、`len=20`。偏移 8、12、16、20 为温度、湿度、气体和光照（float32）。MAX30105 无法提供这些测量值，四项填 NaN。偏移 24～25 为 uint16_t 报警位图，26～27 补零。配置非零 `CONFIG_PARTICLE_IR_LIMIT` 后，有效红外读数达到该值时置 bit 8。通信故障显示黄灯。

以下为独立的光学扩展帧，不带 FrameHeader。仅解析标准帧的接收端无法获得相对烟雾指数或三通道原始值。

| 偏移 | 字段 | 编码 |
| --- | --- | --- |
| 0～2 | magic | 3 个 ASCII 字节，SM2 为实测，SD2 为演示 |
| 3 | valid | 0 无效，1 有效 |
| 4～7 | seq | uint32_t 样本序号，独立于控制帧序号 |
| 8～19 | red、ir、green | 依次为 3 个 uint32_t，各通道范围 0～0x3FFFF |
| 20 | index_state | 0 不可用，1 建立基线，2 就绪 |
| 21 | smoke_index | 0～100 |
| 22 | trend | 0 平稳，1 上升，2 下降 |
| 23 | 保留 | 置零 |

网关兼容 20 字节的 SM1 和 SD1 旧帧，旧帧没有最后 4 字节。仅在 `valid=1` 且 `index_state=2` 时使用指数。网关串口列为 `mac,sample,valid,red,ir,green,source,index_state,smoke_index,trend`。

### 生理数据与报警

网关与 physio 固件已实现生理帧、报警快照和下行 ACK。

physio 每 50 ms 单播一次 `MSG_PHYSIO`（`0x10`），使用 8 字节 FrameHeader 加 16 字节 PhysioData，`src_id=0x01`、`dst_id=0x00`、`len=16`，无需逐帧 ACK。

| 偏移 | 字段 | 类型 | 说明 |
| --- | --- | --- | --- |
| 8～11 | heart_rate | float32 | 心率（bpm） |
| 12～15 | spo2 | float32 | 血氧（%） |
| 16～19 | temperature | float32 | 体温（℃） |
| 20 | battery | uint8_t | 电量（0～100%） |
| 21 | valid | uint8_t | bit 0～4 依次表示心率、血氧、体温、电量、六轴检测有效 |
| 22～23 | alarm | uint16_t | bit 0～5 依次表示摔倒、心率过高、心率过低、电极脱落、低电量、主动求救 |

未使用的位清零。缺少传感器时清除相应有效位，网关隐藏无效读数。例如仅心率、电量和六轴检测有效时，`valid=0x19`。心电波形不包含在此帧中。

每 50 ms 另发 32 字节 `MSG_PHYSIO_RAW`（0x12），src=1、dst=0、len=24，和同批生理帧共用序号。原始帧只允许已批准的在线生理节点发送。旧网关可继续解析 0x10，查看新版 0x12 波形需更新网关。新版网关也能接收旧版 60 字节帧（len=52、每帧 20 点、标志位在偏移 56）。20 Hz 表示报告频率，心率按有效心搏更新，血氧按信号窗口更新。

| 完整帧偏移 | 编码 |
| --- | --- |
| 8～15 | RED、IR 各 uint32_t，最新一组光学原始值 |
| 16～25 | 5 个 uint16_t 心电 ADC 计数，按时间由早至晚，0xFFFF 为缺测 |
| 26 | bit 0 光学原始值有效，bit 1 LO+，bit 2 LO− |
| 27～31 | 保留，填零 |

节点可立即发送 `MSG_ALARM`（0x20）或 `MSG_CLEAR`（0x21）。总长 12 字节，len=4。偏移 8 为 source（上行填自身角色），9 为 level（报警 1、解除 0），10～11 为 flags（uint16_t，上表各位及 bit 8 烟雾）。上行报警按位置位，解除按位清除，解除时 flags=0 清除本节点全部报警。事件使用递增序号，重发沿用原序号。网关对重复事件仍回复 ACK。周期数据中的 alarm 会覆盖该节点上报的报警状态，须同步更新。

网关按位或汇总各节点报警和网关阈值报警。离线不自动解除，撤销授权会移除该节点的报警。下行是**完整快照**，source 为来源角色，多种角色同时报警时为 0xFF。收到 MSG_ALARM 时用 flags 替换先前状态，MSG_CLEAR 清空状态。节点按上表 ACK 格式反向应答。未确认时网关每 500 ms 重发，新上线节点同步当前状态。报警状态不写入 NVS。

## 网关配置

- 圆屏列表点待审节点即可批准。已授权节点进入详情后点标题，选择撤销并确认。撤销后再次接入需重新批准。
- 从系统页进入设置。开机默认 USB，使用 UART0 串口桥（115200），连接前关闭占用串口的监视器。切换蓝牙后选择 SC-Hub，输入圆屏六位码。该码仅用于应用层会话校验，请在可信环境使用。
- 在仓库根目录执行 `./dev -c python -m http.server 8000 --bind 127.0.0.1 -d web`，电脑访问 [配置页](http://127.0.0.1:8000/)。手机访问需将 [单页文件](web/index.html) 部署到可信 HTTPS 站点。浏览器须支持 Web Serial 或 Web Bluetooth，页面会提示可用方式。
- 网页支持审批、撤销、查看在线和报警状态。相对烟雾指数阈值为 1～100，试用默认值 30。首次升级沿用旧版非零阈值，旧版 0 改用 30。新版网页保存 0 可持续关闭网关指数报警。演示数据也参与判断。此设置独立于节点红外阈值。
- 各节点独立计数，连续 3 组有效指数达到阈值触发，连续 5 组降至 max(0, 阈值 − 5) 或以下解除。默认 30 触发、25 解除。无效或断续数据中断计数，不解除已有报警。网关向在线节点下发报警，采集器圆屏红灯快闪。断网时采集器另按固定 30 本地提示，保留最后收到的全网报警直至重新同步。此相对指数未经消防标定。
- 新网关启用 BLE 和较大的应用分区。升级时使用完整镜像（地址 0x0）或上方 flash 命令，包含引导程序和分区表。

## 圆屏网关

使用 LVGL 8.3.11。首次编译图形网关时，main/lvgl.cmake 从官方仓库下载源码到 .local/，验证固定 SHA-256，之后可离线复用。网关在 PSRAM 中使用两块 240×240 RGB565 全帧缓冲。每帧绘制完毕后设置一次地址窗口，发一次 RAMWR，使用两块 8192 字节 DMA 缓冲流水传输。SPI 传输与面板扫描仍可能重叠，实际帧率和撕裂情况需实机验证。

- 系统信息显示网关地址、在线数、信道、运行时间和可用内存。左滑或点底部按钮进入列表。
- 节点列表显示类型、烟雾指数、在线状态和 MAC。每页两条，上下滑动或点左右箭头翻页。点选节点查看信息。
- 环境节点信息显示相对烟雾指数、趋势和最近 30 秒折线。每节点保留 151 个点，纵轴固定 0 到 100，丢样留空。左滑或点“原始数据”查看红光、红外、绿光 ADC 值。
- 右滑返回上一级。传感器故障、失联或数据超过 1.5 秒时隐藏过期数值。触控使用 I²C GPIO6/7，GPIO5 中断和 GPIO13 复位。

圆屏硬件参考[微雪文档](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.28)，GC9A01A 初始化参考[Espressif esp-bsp](https://github.com/espressif/esp-bsp/blob/master/components/lcd/esp_lcd_gc9a01/esp_lcd_gc9a01.c)。
