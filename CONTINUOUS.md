# Pi 5 的 DVB 连续传输和高频调幅

实机为 Raspberry Pi 5 Model B Rev 1.0，内核 6.18.39+rpt-rpi-2712。接收机为 Windows 上的 RTL-SDR R828D，暗室近场接收，采样率 2.048 MS/s。Pi 4 依据 BCM 源码、Cortex-A72 构建和离线测试核对。

## DVB 相位与数据传输

两条路径共用 `src/dvb/dvbrf.cpp` 的命令行、文件读取、编码器及相位映射。DVB-S 按每字节从高到低的四个符号发送。DVB-S2 每个短帧包含 8,190 个符号。三次谐波交换相位表中的 1 和 3。循环读取保留编码器状态，有限输入在文件结束时排空尾部。

Pi 4 的 `phasedmasync.cpp` 使用循环 DMA 控制块。Pi 5 的 `piophasedmasync.cpp` 和 `piosender.h` 通过 GPIO4 输出。载波相位按整周回绕，每个符号累计串行时钟余数，跨缓冲区保留相位和未满 32 位的尾字。基频不超过 25 MHz，分频 3、2.5、2 对应 66.667、80、100 Mbit/s。每个载波周期和每个符号至少有四个串行位。

`src/librpitx/tx0` 使用 DMAengine 的 TX0 通道和 16 个 256 KiB 缓冲区。预填四个缓冲区后启动，短数据在结束时启动。每条硬件链传输 1 GiB，提前排队下一条链。内核检查已消费的数据量，欠载时返回错误。链间切换依赖内核中断调度。

## 验收方式

使用 `make -C src/librpitx/tx0 load` 编译并加载内核模块。需要与运行内核匹配的头文件、acl 以及当前用户对 /dev/pio0 的访问权限。加载外部模块会设置内核的外部模块标志。本机未修改启动配置，重新启动后需要再次执行加载命令。仓库程序使用 `./dvbrf` 等相对路径。

`make -C src check-dvb-rx` 使用 FFmpeg 的 605 个源包和独立的 leandvb。五种 DVB-S、十种 DVB-S2 和两项七次谐波测试共 17 组。另有 ARM32 编码器字节比对、GNU Radio 帧头比对、带未定义行为检查的定时测试。详见 [Pi 5 验收记录](PI5_VALIDATION.md)。

射频测试使用 500 kSym/s，DVB-S2 采用短帧和 0.35 滚降系数。有限传输在 821 个视频包前后各放置 205 个同步用的真实 TS 包。解码器读取整段实测 IQ，去除直流、固定频移和低通滤波后由原版 leandvb 解码。关闭 LDPC 位翻转。解码完成后检查输出中是否存在连续 154,348 字节的完整视频，首字节位置必须为 188 的整数倍。同步用的包不计入视频包数。参考文件 SHA-256 为 `c4c32ebcaa08894c07ed77ea7d337a84993ad2d193f01cd8136ff5d933bd7c36`。

Pi 4 兼容构建和 Pi 5 构建均通过 17 组基带解码。Pi 5 的 `check-streams` 在关闭引脚输出的真实状态机上通过 15 种码率，`check-control` 通过。另用同一内部构建执行 `timeout --preserve-status -s INT -k 3s 92s .phase2/dvb-int -m dvbs -l -i .phase2/chamber/video.ts -c 1/2 -f 75000000 -s 500000`，以 100 Mbit/s 运行 92.31 秒，跨越 85.90 秒的描述符换链点，正常排空退出。该检查验证进程和 DMA 持续运行，无法测量换链期间的射频波形。

45 MHz 循环发射使用 `-l` 直接读取 821 包原文件，10.5 秒后发送 SIGINT。DVB-S 1/2 解出 3,315 包，从下标 2 开始连续 3,313 包与循环输入相同，包含三份完整视频。DVB-S2 1/2 解出 3,095 包，全部与从下标 1 开始的循环输入相同，包含两份完整视频。这两次录音都只出现一次接收锁定，使用固定频移和滤波。不同频率和不同次采集得到的结果有差异。

最终设置下 DVB-S 再次录制的 `checkloopdvbs` 解出 3,305 个包，从参考文件下标 48 开始逐字节一致。DVB-S2 的 `altloopdvbs2` 与该次 DVB-S 使用相同的三字 FIFO 请求阈值。测试期间也比较了四字阈值，51 MHz 的 1/4 录音中出现过相邻帧间距缩短 23 个符号。最终代码为每次四字 DMA 传输保留一个 FIFO 位置。

## 有限视频的接收记录

表内每项均来自一次独立采集，连续匹配 821 个源包。不同录音使用过三字和四字 FIFO 阈值。表内选取成功采集，不能据此计算多次试验的平均丢包率。前缀 lower、lab、test、next 表示 43 MHz，alt 表示 45 MHz，mid 表示 51 MHz。

| 模式 | 码率 | 接收文件名，省略 .iq | 视频起始包下标 | 接收处理 |
| --- | --- | --- | --- | --- |
| DVB-S | 1/2 | lowerdvbsrate12 | 179 | 固定参数 |
| DVB-S | 2/3 | testdvbsrate23 | 155 | 固定参数 |
| DVB-S | 3/4 | labdvbsrate34 | 139 | 固定参数 |
| DVB-S | 5/6 | labdvbsrate56 | 187 | 固定参数 |
| DVB-S | 7/8 | lowerdvbsrate78 | 195 | 固定参数 |
| DVB-S2 | 1/4 | altdvbs2rate14 | 193 | 录音相位补偿 |
| DVB-S2 | 1/3 | nextdvbs2rate13 | 201 | 固定参数 |
| DVB-S2 | 2/5 | labdvbs2rate25 | 200 | 固定参数 |
| DVB-S2 | 1/2 | lowerdvbs2rate12 | 200 | 固定参数 |
| DVB-S2 | 3/5 | altdvbs2rate35 | 85 | 录音相位补偿 |
| DVB-S2 | 2/3 | labdvbs2rate23 | 134 | 固定参数 |
| DVB-S2 | 3/4 | altdvbs2rate34 | 134 | 固定参数 |
| DVB-S2 | 4/5 | labdvbs2rate45 | 196 | 固定参数 |
| DVB-S2 | 5/6 | testdvbs2rate56 | 178 | 固定参数 |
| DVB-S2 | 8/9 | labdvbs2rate89 | 186 | 固定参数 |

固定参数复测时，43 MHz 的 1/4 最长连续匹配 819 包，3/5 最长连续匹配 601 包。45 MHz 的对应录音通过第四次方载波估计和针对该录音的四分之一周相位修正恢复完整视频。部分同步区仍有 BCH 失败帧。未拼接不同录音，未插入符号。51 MHz 循环出现过多次失锁，仍无法保证任意载频下持续零丢包。

## 复核数据

在接收数据包解压目录中，使用 Python 3、NumPy 和 SciPy 执行以下检查。重新从 IQ 解码需要与基带测试相同的 leandvb，放在 `leanwork/src/apps/leandvb`。命令 `python3 -B continuous/verify.py 文件名` 接受省略扩展名的录音名称。相位补偿和对应的原版解码器命令见 `recv45/README.md` 和 `recv45/final.txt`。

```sh
(cd continuous && sha256sum -c iq.sha256)
python3 -B continuous/score.py lowerdvbsrate12 testdvbsrate23 labdvbsrate34 labdvbsrate56 lowerdvbsrate78
python3 -B continuous/score.py nextdvbs2rate13 labdvbs2rate25 lowerdvbs2rate12 labdvbs2rate23 altdvbs2rate34 labdvbs2rate45 testdvbs2rate56 labdvbs2rate89
python3 -B continuous/score.py checkloopdvbs altloopdvbs2
(cd recv45 && python3 -B check.py)
python3 -B linear.py pwm43 pwmlevel pwm83 pwm99 pwmiq
python3 -B measure_rf.py pwmam pwmusb
```

## PIO 幅度

PIO 与 PLL 采用相同的幅度分级。内部状态机在 77.5 kHz 下分别发送 12,001 个 AM 和频率幅度样本，耗时 0.2511 秒和 0.2511 秒。使用 GPIO4 输出 17 MHz 基频，在 51 MHz 接收三次谐波，按下述阶梯测试得到九个单调幅度。包括静音噪声在内，RFA 和复数 IQ 的最大偏差分别占满量程的 1.721% 和 1.773%。

## 高频 PLL 幅度

Pi 4 的 `amdmasync.cpp`、`iqdmasync.cpp` 和 Pi 5 的 `rp1plan.h`、`pllburst.cpp` 使用相同的幅度分级。AM 对绝对值乘以八再四舍五入，普通 IQ 对模长乘以八再向下取整，频率与幅度模式对 Q 四舍五入。幅度限制为 0 到 8，零档关闭输出。Pi 5 在 GPIO6 上保持 PLL 锁定，以居中脉宽控制导通时间，低采样率下将每个样本细分成多个开关周期。

48 kS/s 输入，19 段上升和下降阶梯，每段 30 ms。接收端对复信号进行 8 kHz 低通，取每段中间 15 ms 的包络中位数，按满幅段归一化。包括静音噪声在内，各档单调，采集未削波。

| 载频 | 模式 | 相对九个标称幅度的最大偏差，占满量程 |
| --- | --- | --- |
| 43 MHz | RFA | 0.581% |
| 51 MHz | RFA | 0.326% |
| 83 MHz | RFA | 0.983% |
| 99 MHz | RFA | 0.294% |
| 51 MHz | 复数 IQ | 0.330% |

51 MHz、1 kHz 单音，目标调制度 75%，实测 75.6%。USB 单音峰值为 +997.07 Hz。结果反映指定接收带宽内的包络。八档量化、开关边带、负载变化和更高次谐波上的幅度误差需要分别评估。
