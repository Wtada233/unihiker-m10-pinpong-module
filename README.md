# UNIHIKER pinpong 内核模块（mainline Linux 7.4 移植）

从 UNIHIKER M10 V0.5.0 自带的闭源预编译模块
`pinpong_linux_module_6_1.ko`（author `liuzhixin`, GPL 标签）反编译重建，并适配到当前
mainline Linux **7.4.0**（`unihiker-kernel-7.4.0`）。

## 来源与反编译

- 原件：`pinpong_linux_module_6_1.ko`，757K，带完整 DWARF debug info，源路径
  `/home/rockchip/rk3308bs/pinpong/pinpong-linux-fw/`，21 个源文件，`vermagic`
  `6.1.118 SMP preempt mod_unload aarch64`。
- 使用 Ghidra 12.2 headless 反编译全部函数（236 个），结合 DWARF 函数签名、局部变量名、
  行号表、符号表与 `.rela.data`/`.rela.rodata` 重定位恢复静态初始化和协议帧。
- 重建后的源码按功能合并为：

| 文件 | 对应原反编译来源 |
|---|---|
| `src/pinpong_protocol.c` | `pinpong_protocol.c` |
| `src/pinpong_core.c` | `pinpong_control_uart.c`, `pinpong_linux_config_dev.c`, `pinpong_linux_appCount.c`, `pinpong_linux_fw.c` |
| `src/pinpong_gpio_adc.c` | `pinpong_linux_gpio.c`, `pinpong_linux_adc.c` |
| `src/pinpong_sensors.c` | `pinpong_linux_2812.c`, `pinpong_linux_buzzer.c`, `pinpong_linux_dht.c`, `pinpong_linux_ds18b20.c`, `pinpong_linux_icm20689.c`, `pinpong_linux_sr04.c`, `pinpong_linux_gp2y.c`, `pinpong_linux_ir.c` |
| `src/pinpong_i2c.c` | `pinpong_linux_i2c1.c` |
| `src/pinpong_spi.c` | `pinpong_linux_spi0.c`, `pinpong_linux_spi1.c` |
| `src/pinpong_pwm.c` | `pinpong_linux_pwm.c` |
| `src/pinpong_serial.c` | `pinpong_linux_serial.c` |

反编译时保留的是板子上已经打过 I2C 旧协议补丁的 6.1 模块（`smbus_write` 使用
`[0x11, addr, 1, cmd, ...]` / type1 cmd2，`smbus_read_data` 使用 `[0x11, addr, len, len]` /
type1 cmd3），因此移植版继续兼容 GD32 `f89e` 固件。

## 适配 mainline Linux 7.4 的改动

- `class_create()` 在 7.4 只接受 name（旧 `__class_create(owner, name, key)`）。
- `platform_driver.remove()` 改为 `void`。
- `gpio_chip.set` 改为返回 `int`；GPIO 基址保持 200（48 路，对应 pinpong 的
  `/sys/class/gpio/gpio200..247`）。
- `sysfs_create_group()` 使用 `&dev.kobj`。
- PWM 7.4 改为 `pwmchip_alloc()`/`pwmchip_put()` + 私有数据，`pwm_chip` 不再允许静态内嵌；
  保留 32 通道，`/sys/class/pwm/pwmchip2`（前两个 pwmchip 来自 rk3308 PWM）。
- SPI 7.4 移除 `spi_alloc_master()`，改用 `spi_alloc_host()`；`spi_device.chip_select[]`
  为数组；`transfer_one_message()` 必须显式设置 `msg->status = 0`，否则 `spi_sync` 返回
  `-EINPROGRESS`。
- 7.4 spidev 移除了通用 `"spidev"` spi_device_id，改用已支持的 `"spi-sensor"` modalias，
  仍生成 `/dev/spidev3.0`、`/dev/spidev4.0`。
- IIO 7.4 下板载 rockchip saradc 占用 `iio:device0`，ADC 设备顺序调整为
  `iio:device1`(null), `iio:device2..10` -> GD32 ADC 2..10，并设置 `indexed=1` 生成
  `in_voltage0_raw`，保持 pinpong `iio:deviceN` 映射。
- TTY 7.4 的 flip buffer API 接收 `struct tty_port *`；`tty->driver_data` 保存 pinpong
  tty_port 包装；使用标准 `tty_port` 引用计数。
- 其余：`kstrtoull` 类型、`spi_delay_exec`、`devm_iio_device_alloc`/`iio_device_register`
  等按 7.4 头文件调整。

## 构建

依赖 mainline 内核构建树 `mainline-kernel/.work/kbuild`（已完成 `Image modules` 构建）和
Docker 镜像 `unihiker-mainline-kbuild:bookworm`。脚本会自动识别同级仓库
`../mainline-kernel` 或作为 submodule 时的父仓库 `..`，也可以显式指定
`MAINLINE_KERNEL=...`：

```sh
./build.sh
# 等价于：
docker run --rm -v /home/LankeOS/unihiker/mainline-kernel:/work \
  -v /home/LankeOS/unihiker/pinpong-module:/m unihiker-mainline-kbuild:bookworm \
  sh -c 'make -C /work/.work/kbuild M=/m ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules'
```

产物 `pinpong_linux_module.ko`：

- `vermagic: 7.4.0 SMP preempt mod_unload aarch64`
- `license: GPL`
- `name: pinpong_linux_module`
- sha256 `793a0ad6a0cb2f183fb4db0730b2052828fac67a22f39ed2b63e30a462d7b845`

## 内核集成、板上安装与实测

module 已作为 submodule 放在 `mainline-kernel/pinpong-module`，由
`mainline-kernel` 构建流程自动构建并安装到内核模块目录：

```text
/lib/modules/7.4.0/updates/pinpong_linux_module.ko
```

`mainline-kernel/scripts/build-in-container.sh` 会在构建内核 `Image modules` 后执行：

```sh
make -C "$KOBJ" M="$PINPONG_DIR" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
make -C "$KOBJ" M="$PINPONG_DIR" ... INSTALL_MOD_PATH="$PKGROOT" \
    INSTALL_MOD_STRIP=1 DEPMOD=true modules_install
depmod -a -b "$PKGROOT" "$KREL"
```

模块随 `unihiker-kernel-7.4.0` Debian 包装入 `/lib/modules/7.4.0/updates/`，并由
`scripts/verify.sh` 校验 `modules.dep` 与 `vermagic 7.4.0`。

`pinpong/base/gd32/anaysis.py` 不再从 Python 包目录选择旧 `4_4/6_1` 模块，而是直接加载
内核模块路径：

```python
krel = os.uname().release
module_path = os.path.join("/lib/modules", krel, "updates",
                           "pinpong_linux_module.ko")
```

板子及备份 rootfs 的 `/usr/local/lib/python3.13/dist-packages/pinpong/base/gd32/` 下
`pinpong_linux_module_4_4.ko`、`pinpong_linux_module_6_1.ko`（以及过渡用的 `_7_4.ko`）
已删除。

板载 `7.4.0` 已实测：

- `python3 .../anaysis.py`：从 `/lib/modules/7.4.0/updates/pinpong_linux_module.ko`
  自动 `rmmod`/`insmod`，`pinpong update success`。
- `Board("UNIHIKER").begin()`：版本 `[1, 1]`，`other moudle init success`。
- GPIO P0 输出/回读、ADC P0、PWM P2（pwmchip2/pwm7 period/duty/enable/polarity）、
  I2C `/dev/i2c-4`、SPI `/dev/spidev3.0`/`spidev4.0`、TTY `/dev/ttySP0` 打开/写、
  buzzer `pitch()`、DHT11/DS18B20 设备路径均正常。
- `rmmod` 在清理 sysfs 导出的 gpio/pwm 后可正常卸载。

主机备份 rootfs 已同步新 `unihiker-kernel-7.4.0` 包内容、`/lib/modules/7.4.0/updates/`
模块、dpkg info 与 `anaysis.py`，并删除旧 pinpong 模块。`rkfw/update.img` 尚未重新打包。
