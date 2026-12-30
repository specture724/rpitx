# Raspberry Pi 5 移植验收记录

本次 DVB 连续传输和高频 PLL 幅度测试见[接收与幅度记录](CONTINUOUS.md)。Pi 5 的 DVB 实机测试需要执行 `make -C src/librpitx/tx0 load`。

验证环境为 Raspberry Pi 5 Model B Rev 1.0，AArch64，内核 6.18.39+rpt-rpi-2712。代码基于主仓库 450380b、子模块 5f62690 及两处工作目录内的修改。构建时需要同时保留两个工作目录。2026 年 12 月 29 至 30 日的跨机器接收结果、测试条件和限制见[暗室实测记录](CHAMBER.md)。

## 本机复现

在仓库根目录运行。需要 SoX、Python 3、libsamplerate0-dev、编译依赖和已初始化的子模块。ARM32 参考比对还需要 arm-linux-gnueabihf-gcc 和 AArch32 执行支持。

```sh
mkdir -p .phase2
export TMPDIR="$PWD/.phase2"
make -B -C src/librpitx/src -j3
make -B -C src -j3 all ../piofm ../pio_fsk ../piam ../pifm ../pidcf77
make -C src check check-arm
make -C src check-ft8 check-pocsag
export PATH="$PWD/.phase2/leanwork/src/apps:$PWD/.phase2/modem/redsea/build:$PWD/.phase2/modem/usr/bin:$PATH"
export PYTHONPATH="$PWD/.phase2/sstv-ref"
make -C src check-tones check-morse check-ook check-freedv check-rds check-codes
make -C src check-ssb check-dvb-rx
make -C src check-fsq FLDIGI_SRC="$PWD/.phase2/fldigi-4.2.06/src"
make -C src check-iq IQ_INPUT="../.phase2/windows.iq ../.phase2/rx145000000.iq ../.phase2/rx443000000.iq"
make -C src check-streams IQ_INPUT="../.phase2/windows.iq ../.phase2/rx145000000.iq ../.phase2/rx443000000.iq"
PYTHONPATH="$PWD/.phase2/modem/usr/lib/python3/dist-packages" make -C src check-control
```

Pi 5 编译了 24 个程序。PIO 生产程序和内部测试使用当前内核的 `/lib/modules/$(uname -r)/source/include`。交叉编译时可指定 `PIOFM_INC` 为目标内核的 include 目录。使用 Cortex-A72 编译选项和 `PIOFM_INC=`，另行编译了 22 个通用程序。Pi 4 真机运行仍待验证。安装测试使用独立目录，系统目录中的旧版程序保持原样。请在仓库中使用带有 `./` 前缀的程序路径。

## 各项验证

| 程序 | 构建、基带和片内验证 | 额外接收和测量项目，结果见[暗室记录](CHAMBER.md) |
|---|---|---|
| `tune`、`rpitx -m VFO` | 频率规划、占用判断、GP2 和 PLL 寄存器恢复、GPIO4/6 复核，`tune` 在 145 MHz 通过 RTL-SDR 实际接收 | 独立基准校频、引脚电平、谐波、VFO 单独实测 |
| `rpitx -m RF/RFA` | 40,000 条 16 字节记录逐条检查，采样率为 8 kHz | 频偏、谐波和调幅线性 |
| `rpitx -m IQ/IQFLOAT`、`sendiq` | 文件校验、管道、滤波、共享内存动态调谐，三份实采 IQ 送入真实 RP1 | 射频镜像抑制、切换瞬态和音质 |
| `piofm`、`pio_fsk` | 共用 PIO 定时模型、实际 DMA 排空、异常输入后重新申请状态机 | 波形边沿与丢样 |
| `piam`、`pifm` | 用仓库音频检查单声道 9,840 帧、双声道 9,841 帧，逐帧比对 AM 幅度与 FM 频偏 | 调制后的输出质量 |
| `pissb` | 上下边带、单声道和双声道混合、WAV 与原始 IQ 比对，三组音调镜像抑制至少 68.47 dB | 实际发射的载波泄漏和镜像抑制 |
| `pidcf77` | 按德国当地时间生成下一分钟，检查 288 万条 48 kHz RFA 记录、日期、时分和三组偶校验 | 闰秒公告、实际幅度与时码接收 |
| `pisstv` | 320×256 RGB，Martin 1 逐样本比对，截断输入拒绝 | 接收图像、行偏移 |
| `pirtty`、`pifsq` | RTTY 独立解码，FSQ 频偏与 fldigi 字符表和 CRC 比对 | 空中字符解码、符号时序 |
| `pichirp`、`foxhunt` | 四种扫频周期，两个一秒音调逐样本比对 | 频谱和引脚实际时序 |
| `morse`、`sendook`、`piopera` | CW 独立解码，OOK、PWM、PPM 序列和文件输入验证，Opera 参考帧和七种速率比对 | 实际点划间隔、脉冲宽度、Opera 接收解码 |
| `pocsag`、`pift8`、`corel8` | Costas 阵列、同步和帧序，FT8 基带解码，POCSAG 片内计频与独立解码 | Corel8 接收解码、空中频移、时隙 |
| `freedv`、`pifmrds` | FreeDV 800XA 通过 Codec2 基带解码，RDS 通过 redsea 基带解码 | 实际语音质量和 RDS 射频接收 |
| `spectrumpaint` | 256 级像素映射测试 | 实际频谱亮度和带宽 |
| `dvbrf -m dvbs` | 2,000 个包与 ARM32 外编码器逐字节一致，五种码率通过 leandvb 解码 | 射频接收锁定和误码率 |
| `dvbrf -m dvbs2` | 十种短帧码率各 400 个包的离线测试，GNU Radio 帧头比对和 leandvb 解码。1/4、3/4 各配三种滚降系数，每组 2,000 个包与 ARM32 逐字节一致 | 射频接收锁定和误码率 |

## 基带和时序验证

树莓派主构建及 Cortex-A72 目标构建均通过下列检查。测试依赖包括 minimodem 0.24、PySSTV 0.5.10、Pillow、NumPy、SciPy、multimon-ng、libcodec2-dev 和 fldigi 4.2.06 源码中的 `src/include/crc8.h`、`src/fsq/fsq_varicode.cxx`。命令里的路径对应本机工作目录，额外测试依赖保存在 .phase2。

- `pisstv`、`pirtty`、`foxhunt` 在参数前添加 `-S` 时输出 100 kS/s 原生 float32 频偏数据。Martin 1 使用仓库示例图，提示音、VIS 和 256 行图像与 PySSTV 比对，另检查头部静音和结束音，共 11,744,017 个样本。minimodem 恢复 5 组 RTTY 文本，包括空格分隔的数字组。
- `pichirp -S` 按 200 kS/s 输出一个周期。检查 2、3、1,025、1,000,000 个样本的三角扫频。foxhunt 的两段频偏为 1,100 Hz 和 91,100 Hz，各一秒。
- `pifsq -S -c 呼号 消息 频率` 使用 2 kS/s 和 2 波特，27 条消息逐样本通过比对。省略 -c 时保留仓库原有示例呼号，实际使用需指定自己的呼号。
- `freedv -S` 每个输入符号输出 10 个频偏样本。使用 SAMPLE_FREEDV.rf 和 400 波特，按连续相位生成 8 kHz 解调输入，Codec2 报告 169 个数据块中 168 个同步，恢复 107,520 个语音采样点。
- `morse -S` 输出 0 和 1 字节，PARIS 为 50 个时间单位。15、20、24 WPM 的文本使用 multimon-ng 解码。另检查 SIGINT、SIGTERM。`sendook -d -v` 检查电平、持续时间、输入边界和文件格式。
- `corel8 -S` 和 `piopera -S` 输出 JSON 符号序列和定时参数。检查命令行可以传入的 183 组 Costas 排列、同步序列和多字符帧。Opera 的七种模式逐位比对三组参考帧，每帧 239 位。
- `check-rds` 使用 redsea 1.4.0-SNAPSHOT（b16943e）解码 228 kHz 复合基带。无音频、单声道和双声道各 20 秒，每组恢复 226 个 RDS 数据组，节目识别码为 0x1234，台名和广播文本均为 RPITX5。另用命名管道检查控制端断开、重新连接以及 PS、RT、TA 指令。

## DVB 独立接收测试

`check-dvb-rx` 需要 FFmpeg、NumPy、GNU Radio DTV 和启用 DVB-S2 的 leandvb（LeanSDR work 分支 84c59e1，编译选项 `-DLEANSDR_EXTENSIONS`）。`dvbrf -S` 按字节输出相位编号，测试按指定谐波恢复相位，用每符号四个复数采样点生成基带，速率 500 kSym/s。GNU Radio 的 `dvbs2_physical_cc` 对十种码率的 90 个帧头符号均逐一匹配。

FFmpeg 生成 605 个 MPEG-TS 包。将同一文件末尾与开头各 128 个包放在前后供接收器同步。五种 DVB-S 码率、十种 DVB-S2 码率及两种模式下 3/4 码率的七次谐波相位测试，共 17 组。leandvb 每组均完整恢复中间 605 个包，逐字节一致。DVB-S2 关闭了 LDPC 纠错。另检查单包输入、载波恒定相位、截断和不同步输入。DVB-S 文件结束时补入 12 个空包，DVB-S2 将有剩余数据的最后一帧补齐。循环模式在文件交界处连续编码。

## 音频输入

`piam -e` 将归一化音频映射为 0 至 1 的包络，`pifm -n` 使用 7,000 Hz 满量程频偏。`pissb` 读取 48 kHz 单声道或双声道音频，默认输出上边带浮点 IQ WAV，`-L` 选择下边带，`-S` 输出原始交错 float32 IQ。每组 49,001 个采样点，频率为 500、1,000 和 2,200 Hz，镜像抑制分别为 71.75、70.47 和 68.47 dB。三个菜单脚本均支持将第一个参数设为 `-S`，只输出转换后的数据。

## IQ 数据和控制

`rpitx -S` 检查 IQ、IQFLOAT、RF、RFA 的文件和分段管道输入。测试覆盖截断样本、非有限数值、结束位置和参数边界。`sendiq -S` 输出交错 float32 样本。i16、u8、float、double 各用 1、3,999、4,000、4,001、12,001 对采样点验证，并检查 DDS 模式。

`sendiq` 接受最高 3.2 MS/s 的输入。超过 200 kS/s 时使用 libsamplerate 低通重采样。400 kS/s 输入的 20 kHz 和 160 kHz 双音经转换后，混叠抑制为 116.77 dB。三份 Windows 实采文件从 2.048 MS/s 转为 186,182 S/s，分别得到 95,279、381,254、381,254 个复数样本。在 ±50 kHz 以内，与 SoX 输出的相关系数保留七位小数均为 1.0000000。

`check-control` 需要 python3-sysv-ipc、sudo 和空闲的 GPIO4/6、GP2、视频 PLL。测试程序检查内部构建标记，使用真实 SysV 共享内存，在 1、2、145、443 MHz 内部时钟间切换，检查 IQ、DDS、驱动设置、SIGTERM、SIGINT、外部共享内存所有权与引脚恢复。

## RP1 内部硬件测试

从仓库双声道音频截取 0.5 秒，分别运行 `testam.sh`、`testnfm.sh` 和 `testssb.sh` 的 `-S` 输出。每种 24,000 个样本，使用内部测试构建的 `rpitx` 读取。RFA、RF、IQFLOAT 三种模式逐项检查耗时是否在 0.495 至 0.600 秒之间，包含进程启动和退出。三份实采 IQ 分别验证 SoX 预处理的 128 kS/s 浮点输入和原始 2.048 MS/s 无符号 8 位输入。记录见 `.phase2/streams.log`。

`check-pio` 运行真实状态机、DMA、FM、AM、IQ 和 QPSK 程序。测试构建将 SET 和 OUT 引脚数量置零，跳过 GPIO 连接。常规模式每轮 12,001 个样本，48,000 样本每秒，目标 250.021 毫秒。压缩 QPSK 另测 125,003 个符号，500,000 符号每秒，覆盖未填满的末字，目标 250.006 毫秒，实测 253.861 毫秒。每轮追加一次非法频偏，检查设备释放和下一次短传输。实际连续解码结果见[连续传输测试](CONTINUOUS.md)。

`check-streams` 需要 FFmpeg、SoX、空闲的 /dev/pio0 和 RP1 访问权限。省略 IQ_INPUT 可单独运行 DVB。FFmpeg 生成 205 个 MPEG-TS 包，验证 500,000 符号每秒下 DVB-S 的 5 种码率和 DVB-S2 的 10 种码率，核对进程退出状态和传输时长。标称 145 MHz 对应七次谐波，内部串行器的基频约 20.714 MHz。未连接引脚。

## POCSAG

`check-pocsag` 需要 multimon-ng。使用 `pocsag -S` 导出的真实编码符号，按 22,050 Hz 采样生成鉴频基带，关闭接收端纠错。512、1,200、2,400 波特均通过数字、文本和多地址解码。另检查批次边界、极性、重复、地址和输入长度。

片内测试将同样的编码符号送入实际 pllfskburst，频偏 ±4,500 Hz。两个线程共用起始时间，接收线程通过 FC3 在每个符号内测量一次频率。512、1,200 波特使用 144.999 MHz，2,400 波特使用 51 MHz。计数窗口分别为 625、350、162.5 微秒。三种速率各运行三轮，每轮 1,120 个符号，10,080 个判决全部正确。multimon-ng 关闭纠错，九次都恢复了地址 123457、功能码 3 和正文 Hello World!。测试共享参考时钟和符号定时，未经过引脚、天线和 RTL-SDR。

## PLL 和 FT8

以下检查在视频 PLL 无用户、GP2 空闲、GPIO6 未复用的 Pi 5 上运行。需要访问硬件寄存器。内部测试构建保持时钟输出和引脚输出关闭。需要 WSJT-X、NumPy 和 SciPy。

OOK、定时 OOK、FSK、FM、AM 和两种采样率的 IQ 各重复 5 次。目标 200 毫秒，35 次包含退出清理的实测总时长为 200.120 至 200.186 毫秒。每次检查寄存器及调度策略恢复情况。回读了 2、4、8、12 mA 设置，未测量实际电流。

同一批五轮测试各记录 1.25 秒的 IQ 写入函数返回间隔。48 kS/s 的 299,995 个间隔中，10 个间隔的绝对误差达到或超过一个采样周期，最大为 44.668 微秒。200 kS/s 的 1,249,995 个间隔中，99% 分位数为 37 纳秒，30 个间隔的绝对误差达到或超过 5 微秒，最大为 39.648 微秒。这些数据描述主机调度和写入时序，引脚边沿仍需仪器测量。

```sh
g++ -Wall -std=c++11 -O2 src/librpitx/tests/clock.cpp src/librpitx/src/librpitx.a -o .phase2/check-clock -lm -lrt -lpthread
sudo .phase2/check-clock >.phase2/clock.log
python3 src/pocsag/check_pocsag.py ./pocsag .phase2/check-clock
python3 src/pift8/check_decode.py
```

105、120、144、145、434 和 443 MHz 各测试中心频率、±125 kHz、±1,250 Hz 以及 8 个 FT8 音调。按寄存器回读值推算，78 个频率与目标相差最多 0.492 Hz，未计入晶振误差。每组结束时检查 GP2、PLL 和 GPIO4/6 共 11 个寄存器。

FC0 计数确认 clk_sys 为 200 MHz。FC3 对六组中心频率和 ±125 kHz 偏移共 18 个点测量 PLL 后分频输出，GP2 分频系数均为 1，最大偏差 250 Hz，等于 4 毫秒计数窗口的一个刻度。参考时钟与 PLL 共用晶振，绝对频率和杂散仍需独立仪器验证。

`pift8 -S` 的 23 条消息各 79 个符号与 WSJT-X ft8code 一致，5 条无效输入被拒绝。使用回读分频值和 160 毫秒标称符号时长生成 12 kHz 基带音频，jt9 在两组频率下均能解码呼叫、信号报告和自由文本。此项未测量实际时隙、空中传播或误码率。

## 定时和硬件边界

PIO 的 FM、AM、IQ 基频上限为 20 MHz，DVB 独立相位后端的基频上限为 25 MHz。低于 1 MHz 的 FM 使用半周期计数。AM 和 IQ 使用 32 位相位累加器，每 32 个串行位按包络进行脉冲密度调制。低于 1 MHz 时串行速率为 25 Mbit/s，1 至 20 MHz 为 100 Mbit/s。PLL 使用居中脉宽控制静音和八档幅度，测量时需要滤除开关分量。

子模块测试检查了 672,000 个 PIO 样本、44,100 次定时累加以及 10 种发送后端的非法初始化。50 kHz 载频、48 kHz 采样率、−7 kHz 频偏下，每条路径均保留 48,000 个样本。按指令周期计算，一秒内 FM 的累计误差为 −0.80 微秒，包络开启为 +5.54 微秒，静音为 +1.31 微秒。以上是软件计算值。UBSan 测试通过。

## 独立接收验证

另在 145.125 MHz 和 443.125 MHz 各采集 4,193,792 个复数样本，中心频率比分析频点高 125 kHz。各自前 32 段在目标 ±12.5 kHz 内的峰值分别高于频谱中位数 2.1 dB 和 1.9 dB，削波率均为 0%。这些记录只描述采样时段的环境。三次采样均以 2.048 MS/s 记录，经 SoX 双通道低通抽取到 128 kS/s 后执行内部传输。

Windows 端使用 RTL2832U、R828D，中心频率 100,125,000 Hz，采样率 2,048,000 S/s，增益 8.7 dB。采集 1,048,064 个复数采样点，文件大小 2,096,128 字节，格式为交错无符号 8 位 IQ。文件 SHA-256 为 `6575ad72af2794cf62211f2b4223b67c5fc9c0efceb67eecad935d3a79aab68a`。

Windows 和树莓派使用相同的分析程序处理首 32 段，每段 16,384 点，得到峰值 100,622,066.2 Hz，峰值高于频谱中位数 19.8 dB，削波率 0%。树莓派端独立计算的分段平均峰值为 100,622,046.5 Hz，两者相差 19.7 Hz，小于一个 125 Hz 的频率间隔。

接收机初始化时输出过 PLL 未锁定提示，随后完成调谐和采样。另在引脚输出关闭时运行 32 个频率台阶，每个台阶持续 80 毫秒。Windows 在 145.125 和 443.125 MHz 各采集 9,436,672 个复数采样点。使用前半段搜索时差和频差，后半段各有 1/16 和 6/16 个频率台阶匹配。两组均无法确认接收到了树莓派的信号。软件无法判定外接线材、隔离和衰减条件。

当前树莓派工作目录保留了 `.phase2/windows.iq` 以及 `.phase2/verified-tests.log`、`.phase2/pi-build/sanitized.log`。这些文件由 Git 忽略。可用以下命令复算接收结果。

```sh
python3 pi5_fft_peak.py .phase2/windows.iq 100125000 2048000
python3 pi5_clock_rx.py .phase2/post145 --center 145125000 --clock 145
python3 pi5_clock_rx.py .phase2/post443 --center 443125000 --clock 443
```

## 145 MHz 实际收发

树莓派 GPIO6（物理第 31 针），用户确认天线未连接。使用 2 mA 驱动设置，直接生成标称 145 MHz 基频。Windows 端使用 R828D 和 RTL2832U，以 2,048,000 S/s 采样。每份有效记录包含 2,096,640 个无符号 8 位交错 IQ 复数采样点。两端对四份数据的 SHA-256 校验一致。

| 记录 | 接收中心频率 | 增益 | 实测持续时间 | 接收结果 |
|---|---|---|---|---|
| quietlow145.iq | 144.750 MHz | 8.7 dB | 无脉冲 | 空白对照 |
| corrected145.iq | 145.125 MHz | 28 dB | 156.89 ms | 144,991,086 Hz，全文件削波 6.24% |
| low145.iq | 144.750 MHz | 8.7 dB | 116.94 ms | 144,991,152 Hz，无削波 |
| data145.iq | 144.750 MHz | 8.7 dB | 99.98 ms | 恢复 80 位，无削波 |

共执行三次 `tune` 限时载波测试，进程时限分别为 160、160、120 毫秒，包含时钟初始化。第一次没有保留完整录音。第二次 Windows 标准输出将换行扩展为 CRLF，按原始长度和反向转换逐字节校验后得到 corrected145.iq。低增益和数据测试由接收程序直接写入二进制文件。

数据测试通过独立测试程序 short145.cpp 调用仓库的 pllfskburst，800 波特、频偏 ±800 Hz。Windows 按能量确定起止点，从符号中段相位斜率估计频率，通过 16 位交替前导确定判决门限。两种频率为 144,990,381 和 144,991,980 Hz，间隔约 1,599.44 Hz。未使用纠错。树莓派端独立解码时只提供采样参数、调制和帧格式。两端恢复的十六进制均为 `AA AA 52 50 31 2D 54 45 53 54`，正文为 `RP1-TEST`。一帧中观察到 0 个误码，长期误码率仍待测量。

相对频差约 −8.85 kHz。两台设备均无独立频率基准，未将差值写入树莓派或接收机校准配置。测试后 GPIO4/6 均为空闲，视频 PLL 启用计数为 0。此次测试没有覆盖其他调制方式、谐波或辐射功率。

在单独的 145 MHz 采样包解压目录中运行 `python decode145.py` 可以离线复核四份录音，需要 NumPy 和 SciPy。
