# Raspberry Pi 5 上的 rpitx

[English](README.md) · [功能验证](PI5_VALIDATION.md) · [暗室测量](CHAMBER.md) · [连续传输和调幅](CONTINUOUS.md)

这个分支把 rpitx 移植到 Raspberry Pi 5 的 RP1 控制器，保留较早机型的 BCM 实现。测试平台为运行 64 位 DragonOS 的 Raspberry Pi 5 Model B，内核版本为 `6.18.39+rpt-rpi-2712`。

## 获取源码并离线验证

使用 Git 递归克隆即可取得主仓库指定的三个依赖版本。GitHub 自动生成的源码压缩包不包含子模块内容。Pi 5 硬件支持需要与当前内核匹配的头文件，其中应包含 `linux/pio_rp1.h`。

```sh
sudo apt-get update
sudo apt-get install git build-essential libsndfile1-dev libsamplerate0-dev sox python3 python3-numpy
git clone --recurse-submodules https://github.com/specture724/rpitx.git
cd rpitx
mkdir -p .phase2
export TMPDIR="$PWD/.phase2"
make -C src -j3 all ../piofm ../pio_fsk ../piam ../pifm ../pidcf77
./pift8 -S -m 'CQ DX K1ABC FN42'
make -C src check check-iq
```

示例只打印 79 个 FT8 音调编号，离线检查期间无需发射。已有工作副本更新到此版本后，在仓库根目录执行以下命令同步依赖地址和版本。

```sh
git submodule sync --recursive
git submodule update --init --recursive
```

| 仓库 | 用途 |
| --- | --- |
| [rpitx](https://github.com/specture724/rpitx) | 命令行程序、调制工具、DVB 编码器和测试 |
| [librpitx](https://github.com/specture724/librpitx) | RP1、BCM、时钟控制和 TX0 内核模块 |
| [ft8_lib](https://github.com/specture724/ft8_lib/tree/rpitx-compat) | `rpitx-compat` 分支提供 C++ FT8 编码器 |
| [csdr](https://github.com/specture724/csdr) | 音频和基带处理脚本使用的 DSP 工具 |

## 硬件和安装

Pi 5 的引脚由工作模式和频率共同决定。程序输出的基频可能与目标接收频率不同。GPIO 方波含有多次谐波，台架测试需使用合适的滤波、衰减和屏蔽负载，只在获准条件下使用发射功能。

| 工作模式 | 输出引脚 |
| --- | --- |
| PIO 调制、DVB-S、DVB-S2 | GPIO4，物理第 7 针 |
| 高频 PLL 调制、OOK、FSK | GPIO6，物理第 31 针 |
| 固定载波 | 根据时钟分频条件选择 GPIO4 或 GPIO6，见[频率说明](README.md#carrier-frequency-on-the-pi-5-two-bands-two-pins) |

需要安装到系统目录时，请阅读 [install.sh](install.sh) 后执行 `./install.sh`。该脚本会安装软件包和工具，在 Pi 5 上加载外部内核模块，保留启动时钟配置。单独编译应用程序后，可以直接使用仓库中的 `./` 路径运行。

Pi 5 上的 DVB 发射需要 `/dev/pio0`、`/dev/rpitx-tx0` 和 `acl` 软件包。每次重新启动后，以实际使用者的账户在仓库根目录执行 `make -C src/librpitx/tx0 load`。更新模块时，先结束 DVB 发射，再用 `sudo rmmod rpitx_tx0` 卸载旧模块并加载新模块。

## 测量范围

在 45 MHz、500 kSym/s、码率 1/2 下，使用 Windows 上的 RTL-SDR R828D 接收。每次传输都经历两次 DMA 换链。下表按解码器输出与循环输入逐字节比较。

| 制式 | 采样率 | 录音时长 | 连续匹配包数 |
| --- | --- | --- | --- |
| DVB-S | 2.048 MS/s | 138.243 秒 | 42,124 |
| DVB-S2 | 1.024 MS/s | 138.256 秒 | 39,002 |

其他采样设置出现过接收失锁。不同频率、带宽和运行时长需要分别验证。Pi 4 以源码核查、Cortex-A72 构建和离线比对为依据，未进行 Pi 4 硬件实测。

高频 PLL 调幅提供静音和八个非零幅度等级。在 43、51、83 和 99 MHz 上，接收端经过 8 kHz 低通滤波，阶梯幅度最大偏差为满量程的 0.983%。[测量记录](CONTINUOUS.md)列出了各频点、解码参数和测试限制。

## 许可和署名

原作者为 Evariste Courjaud（F5OEO），Pi 5 移植由 specture724 维护。主仓库保留 [GPL v3 许可文本](LICENCE)。各组件的版权声明和许可条件见对应源码及子模块。
