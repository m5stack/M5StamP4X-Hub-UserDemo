# M5IOE1 IAP 源锁定

[English](UPSTREAM.md) | **中文**

- 仓库：`https://gitlab.m5stack.com/Renletao/io_expander_iap`
- 提交：`5c853a460f84d2bd24daa43490c0cb34c5c0a42e`
- 目标固件：`W (0x57)`，应用地址 `0x4F`
- Bootloader 地址：`0x5F`
- 6 MHz 镜像 SHA-256：`28500D54C2115A63978B1F9EFCD2C68DF858F6F9444716022BAA4F7B4BE078F3`
- 3 MHz 镜像 SHA-256：`99C75691F71469ECA9D1AD9FF16209AA7B1DECFC02222201F12517DD5B1BEE0A`

镜像时钟变体由寄存器 `0xF0` 选择。已进入 bootloader 恢复模式的设备使用受控的 P379 6 MHz 变体。
