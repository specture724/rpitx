# rpitx Raspberry Pi 5 适配 —— 第二轮 Session 交接文档

> 承接 `PI5_SESSION_SUMMARY.md`（第一轮：VFO + PIO 的 FM/AM/IQ）。
> 本轮把**全部工具**移植到了 Pi 5。DVB-S2 在第三轮收尾完成（见第 7 节）。
> 本文档记录做法、结论、踩过的坑。

## 0. 一句话状态

**20 个工具全部构建，全部可在 Pi 5 上发射。** 两个 DVB 编码器的 32 位汇编都已
改写成 C，并与原汇编逐字节一致；树里不再有任何 32 位汇编参与构建。

## 1. 仓库状态（交接时）

工作区干净，全部已推送到 fork，远端实查一致。

| 仓库 | 提交 |
|---|---|
| `rpitx` | `2080404` |
| `src/librpitx` | `5f62690`（主仓库 gitlink 指向它） |

本轮提交（新→旧）：

```
2080404 dvbs2: work-in-progress C encoder, not yet wired in
c7f52a9 dvbs2: reverse-specify the ARM32 encoder and extract its tables
b7d267b dvbrf: replace the DVB-S assembly with C so it builds and runs on 64-bit
ced60c5 tools: get the transmitter backend from the factory, not by construction
dd08b02 tune: two-band RP1 carrier synthesis (GP0 low / pll_video high) and pad drive control
```

librpitx：`5c8e456`（守卫 + pll_video）→ `2797eb7`（burst/slow 后端 + 工厂）→ `5f62690`（DVB-S 相位调制器）。

## 2. 架构：三条后端 + 一个工厂

工具**不再自己选后端**。`librpitx/src/rpitxbackend.{h,cpp}` 的工厂按板子和请求的载波挑：

| 后端 | 用于 | 载波范围 | 定拍 |
|---|---|---|---|
| RP1 PIO + 驱动 DMA | FM/AM/IQ 采样流 | ≤25 MHz | 采样精确，DMA 定拍 |
| `pll_video` + CPU | 其余全部，以及所有 OOK/FSK 突发 | ≤1.6 GHz | CPU 定拍，实测 1.4 ppm/12.6 s |
| PIO 位串行 + NCO | DVB-S / DVB-S2（PSK） | 25 MHz，UHF 靠谐波 | DMA 定拍，载波精确到 0.02 Hz |

工厂函数：`NewFmSender` / `NewAmSender` / `NewIqSender` / `NewOokBurst` /
`NewOokTiming` / `NewFskBurst` / `NewPhaseSender`。非 Pi5 上返回原来的 BCM 类，
**行为完全不变**。

配套的抽象基类：`fmbasesender` `ambasesender` `iqbasesender`
`ookbasesender` `ooktimingbasesender` `fskbasesender` `phasebasesender`。
为了让工具原有的 DMA 环形循环不用改，`fmbasesender` 给
`GetBufferAvailable()/GetUserMemIndex()/stop()` 提供了默认实现
（RP1 后端返回固定块大小并忽略索引）。

## 3. 关键技术结论（接手前必读）

### 3.1 BCM DMA 路径必须守卫
`bcm_host_get_peripheral_address()` 在 Pi 5 返回 `0x1F00000000`，于是所有 BCM
偏移都落到 RP1 的无关寄存器上（DMA_BASE→`0x1F00007000`，PCM→`0x1F00203000`）。
守卫放在 `dma::dma()`——它在多重继承里先于 `clkgpio/pwmgpio/pcmgpio` 构造，
能在任何寄存器写之前退出。`dmagpio` 在 RP1 上传 `len=0`，`gpio::gpio()` 见到
`len==0` 就不映射，避免 `mapmem()` 直接 `exit(-1)`。

### 3.2 载波合成：两个频段、两个引脚
- **GP0 是分频器不是 PLL**。非整数比会让它在 ÷1/÷2 之间抖动，输出变成梳状杂散
  （150 MHz = 200/1.3333 是典型坏例）。所以**只在能整除时用 GP0**（GPIO4）。
- 其余全部走 **`pll_video` → GP2 → GPIO6**（40 针第 31 脚）。实测 VCO 在
  600 MHz–2 GHz 逐档精确（片上频率计验证），保守取 1.6 GHz 上限。
- **整数 N 优先**：VCO 同时是 50 MHz 晶振整数倍且是载波整数倍时关掉 Δ-Σ，
  杂散明显减少。无法整数 N 时会提示最近的可整数 N 频率。
- `pll_video` 空闲（无 DPI/DSI 时），首次占用时保存、退出时归还。

### 3.3 pad 必须显式打开（这是 GPIO6 曾经完全没信号的根因）
RP1 的功能 mux 和输出缓冲器是两层。`PADS_BANK0` 每个引脚的 `OD`
（output disable）**复位值是 1**。GPIO4 恰好被固件打开过，所以只有它有输出。
现在 `enableclk()` 会开 pad 并把驱动从复位默认的 4 mA 提到 12 mA
（`tune -d 2|4|8|12` 可调）。上游的 `padgpio::setlevel(7)` 在 RP1 上是空操作。

### 3.4 CPU 定拍精度（实测）
绝对截止时间累加 + `SCHED_FIFO`，`clock_nanosleep` 睡到 60 µs 前再自旋：

| 场景 | 期望 | 实测误差 |
|---|---|---|
| FT8 79 符号 @6.25 baud | 12.64 s | **1.4 ppm** |
| OOK 20 符号 @4 baud | 5.0 s | 2.4 ppm |
| sendook 2000×300 µs | 0.6 s | 18.4 ppm |
| POCSAG 600 符号 @1200 baud | 0.5 s | 28.1 ppm |
| FM 228 kHz 逐样本变化 | 0.2 s | 0.00 % |

FM/AM 后端会**合并连续相同样本**（RTTY 符号 22 ms 从 ~2200 次写降到 3 次），
但合并有 10 ms 上限——否则 `Set*Samples()` 会立即返回、把定拍推迟到析构。

### 3.5 DVB-S 相位调制器用 NCO 而不是旋转固定模式
上游做法是串行器跑在 `载波×相位数`、循环输出 `0xCCCCCCCC`，旋转 1 位 = 相移 90°。
照搬到 RP1 不行：**PIO 时钟分频器只有 8 位小数**，小分频比下 0.3% 误差再乘以谐波
次数，434 MHz 上偏 570 kHz。

改成：串行器跑在 200 MHz 的**整数**分频（速率精确已知），载波用 **32 位相位
累加器**逐位合成。分辨率 serial/2³² ≈ 0.023 Hz，相位步进 = 累加器加偏移。
生成位流实测 3.1 Gbit/s，需要的只有 100 Mbit/s。

DMA 吞吐实测上限 **5.89 Mword/s**（32 KB 缓冲），所以串行速率定 100 Mbit/s、
载波上限 25 MHz，UHF 走奇次谐波。434 MHz/250 kSym/s 连续 20 秒零欠载。

## 4. 踩过的坑（会重复浪费时间的）

1. **`.gch` 影子头文件**：librpitx 的 Makefile 模式规则用 `$^`，配合 `-MMD` 后
   `.d` 把所有头文件列为依赖，g++ 把头文件也编成了预编译头，之后**覆盖真正的
   头文件**。已改成 `$<`。症状是"改了代码却编译不进去"。
2. **`src/Makefile` 对 librpitx 没有依赖**：改了库之后工具不会自动重链，会拿到
   旧二进制。改库后要 `rm -f <tool>` 再 make。
3. **相对路径**：`make -C src ../tune` 只在仓库根目录对。我在 `librpitx/src` 下
   跑过好几次，得到"成功但没重建"的假象。**建议一律用绝对路径 / `make -C`**。
4. **`SetppmFromNTP()` 内部调用 `Setppm()`**：会误置"用户已指定 ppm"标志，破坏
   整数 N 判定。已改为直接赋值。Pi 5 上 NTP 校的是 BCM2712 时钟，与 RP1 晶振无关，
   **只有显式 `-p` 才应用**。
5. **`tune.cpp` 用 `float` 存频率**：7 位有效数字在 UHF 上量化到 ~32 Hz。已改 `double`。
6. **单指令 PIO 程序必须显式 wrap 到自身**，否则状态机跑过头、不再消费、DMA 超时。
7. 被 `SIGKILL` 杀掉的工具无法清理，可能留下载波并占着 `pll_video`。Ctrl-C 正常。

## 5. 验证手段

### 5.1 ARM32 oracle（本轮最有价值的手法）
**Pi 5 的 A76 支持 AArch32 EL0**，所以原版 32 位汇编能在本机原生运行当金标准：

```sh
sudo apt-get install -y binutils-arm-linux-gnueabihf gcc-arm-linux-gnueabihf
# 汇编前需要 prepend：.arm 和 .syntax divided
arm-linux-gnueabihf-gcc -O2 -marm -static -o ref harness.c fixed.s
```

DVB-S 的 C 重写就是这样验证的：**2000 个包、四种载荷、逐字节完全一致**。
DVB-S2 同法，脚本已固化为 `src/dvb/dvbs2_oracle_test.sh`。

### 5.2 算法自检
- `src/dvb/dvbs_enc_test.c`：PRBS 最大长度、RS 校验子为零、解交织可还原载荷。
- `src/dvb/dvbs2_enc_test.c`：见 7.6。

### 5.3 定拍精度
临时程序构造 `NewFskBurst`/`NewOokBurst`/`NewFmSender`，测总时长对期望的偏差。

## 6. 当前能力矩阵（Pi 5）

| 工具 | 状态 | 后端 |
|---|---|---|
| `tune` | ✅ | GP0（整除时，GPIO4）/ pll_video（GPIO6） |
| `rpitx -m RF/RFA/IQ/IQFLOAT` | ✅ | ≤25 MHz 走 PIO，以上走 pll_video |
| `piofm` `pio_fsk` | ✅ | PIO 独立工具，仅 HF |
| `morse` `sendook` | ✅ | pad OD 位键控载波 |
| `pocsag` `pift8` `corel8` | ✅ | 改写 `fbdiv_frac` 做 FSK |
| `piopera` | ✅ | OOK 包络 |
| `pisstv` `pirtty` `pifsq` `pichirp` `foxhunt` | ✅ | FM，合并相同样本 |
| `freedv` `pifmrds` | ✅ | 高采样率，定拍仍准确 |
| `sendiq` `spectrumpaint` | ✅ | 极坐标（调频 + 键控包络） |
| `dvbrf -m dvbs` | ✅ | NCO 相位调制，外码已改 C |
| `dvbrf -m dvbs2` | ✅ | NCO 相位调制，编码器已改 C（见第 7 节） |

与上游的两处行为差异（已写进 README）：
- **幅度只有 1 bit**：BCM 版逐样本调 pad 驱动强度得到 8 级幅度，RP1 两条路径都
  做不到，所以 AM 是通断包络、SSB 是极坐标调频加键控。
- 高频段输出在 **GPIO6**，不是 GPIO4。

## 7. DVB-S2（第三轮完成）

**详细规格与推导见 `src/dvb/DVBS2_PORT_NOTES.md`。**

### 7.1 范围比想象的小
汇编自己的头部限定：**仅短帧（16200）、仅 QPSK、仅 FEC 1/4 和 3/4**。
所以只需要 2 张 LDPC 表，不是标准全集。

### 7.2 结果
`src/dvb/dvbs2_enc.c` 替换 `dvbs2arm_1v30.s`，**IQ 输出与汇编逐字节一致**：
2000 包 × {1/4, 3/4} × {0.35, 0.25, 0.20} 六种组合全部相同。
`dvbs2_stub.c` 已删除，`src/Makefile` 不再按架构分支。

### 7.3 收尾时改对的四件事
1. **PL 加扰 + IQ 拆分**（原来完全没做）。汇编 `symbols_scramble_and_split`
   的结构必须照抄：15 个输入字节 = 60 个符号 = 两组 30 符号的 I/Q 字，所以
   累加器要在第 8 个字节处**中途吐出**，并把多出的 2 bit 带进下一个字。
2. **模式适配的相位**。流是 `[187 字节载荷][该载荷的 CRC8]`，即 CRC 落在
   下一个包的同步字节位置——原来写成了"前包 CRC 在前"，整条流差 1 字节。
3. **SYNCD** = `(上一帧的溢出字节数 - 1) mod 188` 再乘 8，且要在保存新的
   溢出计数**之前**读。
4. **efficiency** = DFL / 8190 × 1e6（3/4 是 1420268），没有 188/187 修正；
   输出缓冲区间距是 **2208 字节**不是 546×4。

### 7.4 上一轮"数据场几乎全不同"的真正原因
不是相位问题，也不是启动瞬态：**`_dvbs2arm_process_packet` 返回后再读汇编的
`frame` 全局变量已经晚了**。凑满一帧的那个包总有溢出字节，这些字节在返回前
就被搬到了下一帧数据场的开头，也就是覆盖在 `frame+10` 上。所以读回来的是
"当前帧 + 已被下一帧覆盖的前 50 字节"，那 50 字节根本不是未初始化垃圾
（`frame` 是 `.data` 里的 `.space`，开机就是 0）。

对比只用 IQ 缓冲区就没有这个问题。C 侧的 `dvbs2_debug_frame()` 现在在
`emit_frame` 里趁帧还完整时做快照，专供自检程序用。

### 7.5 dvbrf 的命令行
`-c` 现在对 DVB-S2 生效（`1/4` / `3/4`），`-r` 选 rolloff（`0.35`/`0.25`/`0.20`）。
以前这两个参数在 dvbs2 分支被无视，永远发 3/4 + 0.35；不支持的码率现在直接报错
而不是偷偷换一个发出去。usage 里那两行重复的 `-c`（第二行其实是 `-m`）也修了。

```sh
sudo ./dvbrf -m dvbs2 -c 3/4 -i stream.ts -f 434e6 -s 250000 -l
```

### 7.6 三个验证程序（都在 `src/dvb`）
```sh
./dvbs2_oracle_test.sh                      # 与原汇编逐字节对比，需 armhf 交叉编译器
cc -O2 -o /tmp/t dvbs2_enc_test.c dvbs2_enc.c && /tmp/t   # 按标准写的性质自检
```
后者不依赖汇编，检查的是标准本身：CRC8 生成多项式、数据场结构与 SYNCD、
GF(2^14) 上 a^1..a^24 的 BCH 校验子为零、LDPC 校验方程、PL 加扰序列
（标准的两个 18 位 LFSR，8100 个码全对）、PLHEADER 里的 SOF、以及把 IQ
反旋转回 FECFRAME。

最后一项是**环回**：按 dvbrf 的做法把 IQ 字映射成载波相位，再按接收机的做法
解回去（去 PLHEADER、PL 解扰、BB 解扰、按 SYNCD 找包边界），比对进去和出来的
TS。400 包 → 51 帧 → 343 个完整 UP 全部原样还原。**仍未上天线实测。**

### 7.7 oracle 使用要点
- 汇编前 prepend `.arm` 和 `.syntax divided`（它用 `orr r1,r2,lsr#24` 这种
  双操作数移位写法，unified 语法直接拒绝）——`dvbs2_oracle_test.sh` 已代劳
- 想看内部状态就给对应 label 加 `.global`（如 `frame`）
- **`ldpcs_encode` 不能单独调用**：它通过 `control()` 建立的内部指针工作，
  传自己的缓冲区进去它什么都不写

## 8. 常用命令

```sh
# 构建（注意先库后工具，且改库后要强制重链）
make -C /home/dragon/repos/rpitx/src/librpitx/src && \
  sudo make -C /home/dragon/repos/rpitx/src/librpitx/src install
rm -f /home/dragon/repos/rpitx/dvbrf && make -C /home/dragon/repos/rpitx/src ../dvbrf

# 低频段（GPIO4）/ 高频段（GPIO6）
sudo ./tune -f 10000000
sudo ./tune -f 433333333 -p 67 -d 12

# DVB-S（天线在 GPIO4，PIO 路径）
sudo ./dvbrf -i your.ts -f 434000000 -s 250000 -c 1/2 -m dvbs

# 窄带模式（天线在 GPIO6）
sudo ./morse 433333333 20 "CQ"
printf "1234567:hello" | sudo ./pocsag -f 433333333
```

## 9. 还没做的实测（需要 SDR）

- **近端裙边归属未定论**：整数 N 和小数 N 的裙边高度接近，说明 Δ-Σ 不是主因。
  判据：`-d 12` 对 `-d 2`，看裙边**相对载波**的高度变不变——不变是发端的，
  下降是 dongle 过载/倒易混频。
- `-p 67` 是相对某只 dongle 校的。要知道偏的是哪边，需先用已知基准标定 dongle。
- DVB-S 的端到端：用 MiniTiouner 或 SDR DATV 接收机在 434 MHz 锁定解图，
  这会一次性验证 C 版外码 + NCO 调制器。注意 21 次谐波比基波弱约 26 dB，
  必要时用 `-n` 指定更低谐波换取更强信号。
