# ESP32-S3 环境节点与触摸网关

圆屏网关和圆屏环境节点使用 16 MB Flash、UART0（115200 波特）和 ESP-NOW。开发环境锁定在 nix/flake.lock，使用 ./dev 进入 ESP-IDF 5.5.2，无需全局安装 Python 或工具链。

完整镜像命名为 `esp32s3-角色-屏幕[-采集模式].bin`。角色为 environment 或 gateway，屏幕为 lcd，采集模式为 real 或 demo，仅环境节点使用。

## 快速使用

执行 `./firmware help` 查看固件名称与命令。
默认固件均启用圆屏。gateway 是圆屏网关，demo 是圆屏演示采集，env 是圆屏真实采集。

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

### MAX30105 模块接到真实采集节点

| MAX30105 模块引脚 | 微雪 ESP32-S3-Touch-LCD-1.28 |
| --- | --- |
| SDA | 外接排针 GPIO15 |
| SCL | 外接排针 GPIO16 |
| GND | GND |
| VIN / VCC | 接模块规格要求的电源。仅在模块支持 3.3 V 供电时接 3V3。 |
| INT | 留空，驱动通过 I²C 轮询 FIFO。 |

SDA、SCL 在 ESP32-S3 一侧应上拉到 3.3 V。模块端上拉电压取决于模块设计，若为 5 V，使用带电平转换的接口。外接传感器使用 GPIO15/16，板载触摸保留 GPIO6/7。默认 I²C 地址为 `0x57`，速率为 400 kHz。接线后使用 `./firmware flash env <串口>` 烧录真实采集固件。

## 演示模式

在 Particle monitor 中使用 CONFIG_PARTICLE_DEMO 控制环境固件的数据源。默认关闭，sdkconfig.demo 为独立的 demo 构建启用此项。env 使用 sdkconfig.screen，demo 使用 build/lcd-demo.config，gateway 使用 sdkconfig.gateway。各配置可通过 ./firmware 对应角色 menuconfig 单独调整。已有配置优先于默认值。

演示版跳过 MAX30105 和 I²C 初始化，每 20 ms 生成两组带小幅波动的红光、红外、绿光模拟计数。每 30 秒循环一次，包含平稳、上升、平台和回落。节点每秒发送约 5 组，界面显示“环境演示”，网关串口 source 列为 DEMO。演示值不代表实测数据、烟雾浓度或消防报警。

## 相对烟雾指数

环境节点在 components/smoke/smoke_index.c 中计算。每次启动或采集重启时，应在清洁空气中采集 2 秒（200 组）作为基线 B。B 是红光、红外、绿光之和的平均值。之后每 20 组得到一个新均值 S，指数为 25 × (S − B) / B，四舍五入并限制在 0 到 100。零基线不输出指数。与一秒前相比，变化达到 2 点时显示上升或下降，否则显示平稳。指数是实验性的相对光学变化，未做质量浓度或报警标定。启动时已有烟雾或遮挡会影响基线。

## 真实采集

可在 Particle monitor 中调整 MAX30105 的 I²C 引脚。smoke 组件独占 I²C0，smoke_init 分配资源，smoke_restart 配置 100 Hz 三通道采集，smoke_read 每批读取最多 16 组，smoke_deinit 释放资源。通信失败或 FIFO 溢出后等待 2 秒重试。

smoke_sensor 任务负责采集，smoke_events 输出 CSV 并投递最新数据，espnow_io 负责无线注册和发送。真实数据是 18 位原始 ADC 计数。网关串口 source 列为 MAX30105，valid=0 时通道值无效。传感器离线与节点离线独立判定。

## ESP-NOW 通信协议

网关已支持环境节点和生理节点注册、心跳及在线状态显示。**目前只有环境节点可以上报采集数据。** 生理数据和报警的拟议格式见本节末尾。

### 无线配置与节点标识

双方使用 Wi-Fi STA 接口，信道由 `CONFIG_PARTICLE_CHANNEL` 设置（默认 1，范围 1～11）。发送前添加广播或单播 Peer。注册自动接受，通信未加密，MAC 过滤不提供身份认证。

| 标识 | 值 | 角色 |
| --- | --- | --- |
| NODE_GATEWAY | `0x00` | C 组网关 |
| NODE_PHYSIO | `0x01` | A 组生理节点 |
| NODE_ENV | `0x02` | B 组环境节点 |
| NODE_ALL | `0xFF` | 预留逻辑广播地址 |

节点 ID 表示角色，同类设备由发送方 MAC 区分。网关在 RAM 中最多登记 12 个不同 MAC，表满后忽略新 MAC 的注册请求。离线记录保留到网关重启。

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
| MSG_ACK | `0x30` | 网关 → 节点 | 4 | 12 | 8～9 为请求 seq，10 为请求 type，11 为 result（0 表示成功） |

### 注册、保活与重连

1. 未注册时每秒向 `FF:FF:FF:FF:FF:FF` 广播 HELLO，帧内 `dst_id` 仍填 `0x00`。网关按来源 MAC 登记节点，单播 ACK。ACK 的帧头和载荷均回填请求序号。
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

环境节点注册后约每秒单播 5 帧。采集帧使用独立格式，不附加 FrameHeader，也不使用预留的 `MSG_ENV`（`0x11`）。网关仅接收已注册且在线的环境节点数据，不返回采集帧 ACK。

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

### 生理数据与报警（提案，网关尚未实现）

[procotol.h](main/procotol.h) 已定义消息编号和部分载荷结构。以下封装、位分配和发送策略待 A、C 组确认。当前网关会丢弃这些消息，即使生理帧与环境帧同为 24 字节。

建议 A 组每 500 ms 单播一次 `MSG_PHYSIO`（`0x10`），使用 8 字节 FrameHeader 加 16 字节 PhysioData，`src_id=0x01`、`dst_id=0x00`、`len=16`，无需逐帧 ACK。

| 偏移 | 字段 | 类型 | 说明 |
| --- | --- | --- | --- |
| 8～11 | heart_rate | float32 | 心率（bpm） |
| 12～15 | spo2 | float32 | 血氧（%） |
| 16～19 | temperature | float32 | 体温（℃） |
| 20 | battery | uint8_t | 电量（0～100%） |
| 21 | valid | uint8_t | bit 0～4 依次表示心率、血氧、体温、电量、六轴检测有效 |
| 22～23 | alarm | uint16_t | bit 0～5 依次表示摔倒、心率过高、心率过低、电极脱落、低电量、主动求救 |

未使用的位清零。缺少传感器时清除相应有效位，网关隐藏无效读数。例如仅心率、电量和六轴检测有效时，`valid=0x19`。心电波形不包含在此帧中。

建议报警发生时立即发送 `MSG_ALARM`（`0x20`），使用 AlarmData 的 source、level 和 flags 字段。解除时发送 `MSG_CLEAR`（`0x21`）。两类事件均建议使用 ACK 和超时重发，周期生理帧同步当前报警状态。报警等级、解除载荷、重发间隔与去重规则尚待双方确定。

## 圆屏网关

使用 LVGL 8.3.11。首次编译图形网关时，main/lvgl.cmake 从官方仓库下载源码到 .local/，验证固定 SHA-256，之后可离线复用。无屏节点不需要 LVGL。网关用 8 行 RGB565 缓冲区局部刷新，LVGL 调用集中在 gateway_ui 任务中。

- 系统信息显示网关地址、在线数、信道、运行时间和可用内存。左滑或点底部按钮进入列表。
- 节点列表显示类型、烟雾指数、在线状态和 MAC。每页两条，上下滑动或点左右箭头翻页。点选节点查看信息。
- 环境节点信息显示相对烟雾指数、趋势和最近 30 秒折线。每节点保留 151 个点，纵轴固定 0 到 100，丢样留空。左滑或点“原始数据”查看红光、红外、绿光 ADC 值。
- 右滑返回上一级。传感器故障、失联或数据超过 1.5 秒时隐藏过期数值。触控使用 I²C GPIO6/7，GPIO5 中断和 GPIO13 复位。

圆屏硬件参考[微雪文档](https://docs.waveshare.com/ESP32-S3-Touch-LCD-1.28)，GC9A01A 初始化参考[Espressif esp-bsp](https://github.com/espressif/esp-bsp/blob/master/components/lcd/esp_lcd_gc9a01/esp_lcd_gc9a01.c)。
