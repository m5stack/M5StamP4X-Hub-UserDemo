# M5IOE1 IAP Source Lock

**English** | [中文](UPSTREAM.zh-CN.md)

- Repository: `https://gitlab.m5stack.com/Renletao/io_expander_iap`
- Commit: `5c853a460f84d2bd24daa43490c0cb34c5c0a42e`
- Target firmware: `W (0x57)`, application address `0x4F`
- Bootloader address: `0x5F`
- 6 MHz image SHA-256: `28500D54C2115A63978B1F9EFCD2C68DF858F6F9444716022BAA4F7B4BE078F3`
- 3 MHz image SHA-256: `99C75691F71469ECA9D1AD9FF16209AA7B1DECFC02222201F12517DD5B1BEE0A`

The image clock variant is selected from register `0xF0`. A device already in
bootloader recovery mode uses the controlled P379 6 MHz variant.
