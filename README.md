# 小米头戴影院（HMD860 / neptune-y2）Root 完整流程

> 适用机型：小米头戴影院（Mi Cinema Headset，临奇 HMD860 / HMD860A）
> 代号：`neptune-y2` / `neptune_y2`，SoC：**Allwinner H6**（`sun50iw3p1`，全志 VR9）
> 系统：Android 7.1.2，kernel 3.10.65，`user/test-keys` 构建
> 本流程已在本机完整跑通，最终状态：`uid=0(root) context=u:r:magisk:s0`，Magisk 28.1

---

## TL;DR

1. 打开「隐藏设置」→ 开发者选项 → 打开「OEM 解锁」+「USB 调试」

   （验证：`adb shell getprop sys.oem_unlock_allowed`  →  1）

2. 进 Recovery → Apply update from ADB → sideload ota/dump-boot-signed.zip

    → 重启 → `adb pull /sdcard/rootwork/boot_p4.img`

3. 用 Magisk 的 `boot_patch.sh` 在设备上给 `boot.img` 打补丁（不需要 root）

    → 产物命名为 `flash.img` → `adb push` 到 `/sdcard/rootwork/`

4. 再进 recovery → sideload ota/flash-boot-signed.zip（屏幕显示 MATCH 即成功）

5. 重启 → 更新 Magisk → `adb shell su -c id`  →  `uid=0(root)`

**不要用 `fastboot flash`**：这台机器的 Allwinner U-Boot 在写 boot 时会挂死（`usb_read failed`）。写分区一律走第 3 步的 recovery 内直写。

---

## 1. 设备事实（动手前先核对）

### 1.1 身份属性

| 属性 | 值 |
|---|---|
| `ro.product.brand/model` | xiaomi / Mi Cinema Headset |
| `ro.product.device` | `neptune-y2` |
| `ro.build.fingerprint` | `xiaomi/neptune_y2/neptune-y2:7.1.2/N2G48B/20191123:user/test-keys` |
| `ro.build.version.release` | 7.1.2（SDK 25） |
| `ro.boot.hardware` | `sun50iw3p1`（Allwinner H6） |
| `ro.fota.device` | `HMD860` |
| `ro.fota.version` | `HMD860A_V1.2.08_1911231101U` |
| `ro.boot.selinux` / `getenforce` | `permissive`（cmdline）/ 运行时 `Enforcing` |

### 1.2 Bootloader 状态：**没有锁，也不需要解锁**

- `ro.boot.flash.locked`、`ro.boot.verifiedbootstate`、`ro.boot.veritymode` **全为空** → 整机没有 AVB / dm-verity，不存在“锁”的校验链；
- `sys.oem_unlock_allowed=1`（由第 0 步在「隐藏设置 → 开发者选项 → OEM 解锁」打开）；
- `adb reboot bootloader` 可进 fastboot，但这是 **Allwinner U-Boot 0.5 的极简 fastboot**：`getvar all` 不支持、`oem` 命令未知、`partition-size` 也查不到；
- 结论：**boot 分区本身不校验签名，能写就能 root**。真正的障碍是“怎么把文件写进去”，不是“解锁”。

### 1.3 分区表（`/proc/partitions`，块大小 1KB）

| 分区 | 大小 | 用途（已确认） |
|---|---|---|
| mmcblk0p1 | 11823087 KB ≈ 11.3 GiB | **UDISK = /data** |
| mmcblk0p2 | 32768 KB = 32 MB | 未确认（bootloader 相关） |
| mmcblk0p3 | 16384 KB = 16 MB | 未确认 |
| **mmcblk0p4** | **16384 KB = 16 MB** | **boot**（`ANDROID!`，kernel 12552816 + ramdisk 2880121） |
| mmcblk0p5 | 2097152 KB = 2 GB | system（ext4） |
| mmcblk0p6 | 16384 KB = 16 MB | 未确认 |
| **mmcblk0p7** | **32768 KB = 32 MB** | **recovery**（`ANDROID!` + `sbin/recovery` + `res/keys`） |
| mmcblk0p8 | 1048576 KB = 1 GB | cache（ext4） |
| p9–p14 | 16M / 16M / 512K / 15.5M / 40M / 16M | 未确认（含 logger、frp 等） |

boot 头部关键值：`page_size=2048`、`kernel_addr=0x40080000`、`ramdisk_addr=0x41000000`、`cmdline` 为空。

### 1.4 Recovery 的真实能力（决定方案的关键）

- 选择 “apply update from adb” 后，设备是 **sideload 模式**（`minadbd`），`adb shell` 不可用（`error: closed`）；
- recovery ramdisk 里**没有 `/sbin/sh`**，但有 `/sbin/busybox`、`/sbin/recovery`、`/sbin/adbd`；
- 因此 **OTA 包里用 `#!/sbin/sh` 脚本当 update-binary 会直接失败**（`E:Error in ... (Status 255)`，因为 `execv` 找不到解释器）；
- recovery 会**校验整包签名**，但 `/system/etc/security/otacerts.zip` 里的证书就是 **AOSP testkey**（SHA-256 `a40da80a59d170caa950cf15c18c454d47a39b26989d8b640ecd745ba71bf5dc`，e=3，2048-bit）——所以我们可以自己签出合法包；
- recovery 运行在 `u:r:recovery:s0`，**SELinux enforcing**：`mount()` 到 `/data`、`/cache` 允许，到 `/mnt` 被拒（EACCES）；`/data/local/tmp` 属 `shell_data_file`，recovery 写不进去；`/data` 根目录可写，但文件标签 shell 读不了。

---

## 2. 原理总览（为什么绕这么一大圈）

整条链就三件事：

```
testkey 签名 ──► recovery 接受 OTA ──► 执行我们自己的 update-binary（root）
                                          │
                                          ├─ 读 /dev/block/mmcblk0p4/p7  → dump
                                          └─ 写 /dev/block/mmcblk0p4     → 刷入补丁
```

1. **签名**：AOSP 的 OTA 校验是“整包签名”，格式是 zip 注释里的 PKCS#7（无 signedAttrs），摘要覆盖除最后 `comment_size + 2` 字节外的全部内容。我们用公开的 AOSP `testkey.pk8` 复刻 `signapk -w`，签出的包 recovery 直接认。
2. **执行**：recovery 会把包里的 `META-INF/com/google/android/update-binary` 解到 `/tmp` 并 `execv`，**以 root 运行**。因为缺 `/sbin/sh`，必须用**静态 ELF**（本工具包提供两个：dump / flash）。
3. **写盘**：fastboot 写 boot 会挂死，所以直接在 recovery 里 `open("/dev/block/mmcblk0p4", O_WRONLY)` 覆盖写入，写完回读做滚动校验。

Magisk 补丁本身是标准流程：`boot_patch.sh` 只需要普通 shell 权限，在 Android 里跑即可，不依赖 root。

---

## 3. 准备工作

### 3.1 主机环境

- Windows + `adb` / `fastboot`（platform-tools）
- Python 3（仓库里的 `tools/*.py` 需要 `cryptography` 包：`pip install cryptography`）
- 仅当你要**重新编译** update-binary 时需要：LLVM `clang` + `ld.lld`（PATH 中）

### 3.2 工具包内容

```
hmd860-root-kit/
├─ README.md                     ← 本文件
├─ ota/
│  ├─ dump-boot-signed.zip       ← 第 1 步：dump boot/recovery
│  └─ flash-boot-signed.zip      ← 第 3 步：把镜像写回 boot 分区
├─ prebuilt/
│  ├─ update-binary-dump         ← 静态 ELF（dump 用）
│  └─ update-binary-flash        ← 静态 ELF（写 boot 用）
├─ src/
│  ├─ helper_dump.c              ← dump 源码
│  ├─ helper_flash.c             ← 写 boot 源码
│  └─ build.cmd                  ← 一键重新编译
├─ tools/
│  ├─ build_ota.py               ← 组 OTA zip（含 metadata）
│  ├─ sign_ota.py                ← 复刻 signapk -w 的整包签名
│  ├─ verify_ota.py              ← 本地验签（等价于 recovery 的校验逻辑）
│  └─ extract_magisk_kit.py      ← 从 Magisk APK 抽取补丁工具集
├─ keys/
│  ├─ testkey.pk8                ← AOSP 公开测试私钥
│  └─ testkey.x509.pem
└─ metadata.txt                  ← META-INF/com/android/metadata 内容
```

已签名包校验值（SHA-256）：

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `ota/dump-boot-signed.zip` | 3218 | `4ddfe0d94cc8e7c87696a10dd53898d5855529b2b42316874227af02eeda24f7` |
| `ota/flash-boot-signed.zip` | 3274 | `9f0dd9cc43d04744a0d7f51885d29ba929c85adc5dcde7a057a8b3e81f15c1e5` |
| `prebuilt/update-binary-dump` | 4624 | `0a71cd865544f64df78e483650f8e3bdec94aa44b416dc40b679501bf27f3383` |
| `prebuilt/update-binary-flash` | 4720 | `ef2cb1d61d91cbf94652ba3d3e01902282d987efbec28c6172b00a05491e240e` |

> 两个 helper 都已在真机上端到端实测：dump 能正确识别并导出 p4/p7；flash 写入后回读 `MATCH`。

### 3.3 先核对设备（任何一步不对就停）

```bash
adb devices -l
# 期望：23104/00004635  device product:neptune_y2 model:Mi_Cinema_Headset

adb shell getprop ro.product.device          # neptune-y2
adb shell getprop ro.boot.hardware           # sun50iw3p1
adb shell getprop ro.build.version.release   # 7.1.2
adb shell getprop ro.fota.version            # HMD860A_V1.2.08_1911231101U
adb shell getprop sys.oem_unlock_allowed     # 1（第 0 步打开 OEM 解锁后）
```

---

## 4. 正式步骤

### 第 0 步：用「隐藏设置」开启开发者选项 + OEM 解锁

这台机器的系统设置里没有直接暴露开发者选项，但可以安装 **`com.jami.tool.hiddensetting`（隐藏设置，v1.8.3）**，用它进入并打开 OEM 解锁。

**启动方式（任选其一）：**

- 安装「隐藏设置」直接打开；
- 或用 adb 拉起：

```bash
adb shell am start -n com.jami.tool.hiddensetting/com.mobileandroid.tools.hidden.settings.features.access.master.SplashActivity
```

**在应用内：**

1. 进入 **「开发者选项 / Developer options」**；
2. 打开 **「OEM 解锁 / OEM unlocking」**，在确认弹窗里点允许；
3. 顺手确认 **「USB 调试」** 已开启（adb 需要）。

**验证：**

```bash
adb shell getprop sys.oem_unlock_allowed
# 期望输出：1
```

> 本机 `ro.oem_unlock_supported` 为空、`settings get global oem_unlock_*` 返回 `null`，所以**唯一可核对的标志就是 `sys.oem_unlock_allowed=1`**。若为 0 或空，说明开关没生效，回到本步第 2 条重试。
>
> 说明：本机没有 AVB/verified boot，这个开关不会造成 fastboot 级“重锁”，也没有副作用；但它是本流程的一部分，请照做以保证 bootloader 侧状态一致。

### 第 1 步：dump 原厂 boot / recovery

**目的**：拿到和本机 kernel 完全匹配的 boot.img（后续 Magisk 打补丁的基础），同时留下救砖备份。

```bash
# 1) 进 recovery
adb reboot recovery
```

在头显上（用音量/电源键导航）：

```
Apply update from ADB
```

确认 `adb devices` 出现 `sideload` 后：

```bash
adb sideload ota/dump-boot-signed.zip
```

屏幕上应出现：

```
R: p4 = 16777216 bytes
R: p7 = 33554432 bytes
R: DUMP DONE -> /sdcard/rootwork
```

> 没有 `R:` 行、或出现 `E:Error ... (Status 255)`，看第 6 节排查。

然后选 `Reboot system now` 回 Android，取文件：

```bash
adb pull /sdcard/rootwork/boot_p4.img    ./boot_p4.img
adb pull /sdcard/rootwork/boot_p7.img    ./boot_p7.img
```

校验（可选但建议）：

```python
# 前 8 字节必须是 ANDROID!
open("boot_p4.img","rb").read(8) == b"ANDROID!"
```

> `boot_p4.img` = boot（16 MB），`boot_p7.img` = recovery（32 MB）。
> **这两个文件请永久保留**：它们就是本机的救砖镜像。

### 第 2 步：用 Magisk 打补丁（在 Android 里，不需要 root）

从 Magisk APK 里取出 arm64 的补丁工具集，并放到设备上：

```bash
# 主机侧：一键抽取（等价于手工解出 lib/arm64-v8a/* 与 assets/*）
python tools/extract_magisk_kit.py Magisk.apk magisk_kit

adb shell "mkdir -p /data/local/tmp/magisk"
adb push magisk_kit/. /data/local/tmp/magisk/
adb shell "chmod 755 /data/local/tmp/magisk/*"

adb push boot_p4.img /data/local/tmp/boot.img
adb shell "cd /data/local/tmp/magisk && sh boot_patch.sh /data/local/tmp/boot.img"
```

成功的标志是最后出现 `Repack to boot image: [new-boot.img]`，并且 kernel 大小不变（`KERNEL_SZ 12552816`）。

取回并放到 `/sdcard`，供第 3 步使用：

```bash
adb pull /data/local/tmp/magisk/new-boot.img ./flash.img
adb push flash.img /sdcard/rootwork/flash.img
```

> 版本提示：本机验证用 **Magisk 28.1**。
> Magisk 新 UI（约 30.8 之后）在这台设备上会出现“su 授权弹窗不显示”，**30.7 及更早版本正常**。补丁工具本身用哪个版本都行，但**最终安装的 Magisk 应用要和守护进程版本匹配**。

### 第 3 步：把补丁镜像写回 boot 分区

```bash
adb reboot recovery
# 选择 apply update from adb
adb sideload ota/flash-boot-signed.zip
```

屏幕应显示：

```
R: src=... dst=...
R: wrote 16777216
R: verify 16777216 MATCH
```

`MATCH` 表示写入内容与源文件逐字节一致（滚动校验和 + 长度都匹配）。

然后选 `Reboot system now`。

### 第 4 步：验证 root

先更新 Magisk 应用。

```bash
adb shell su -c id
# uid=0(root) gid=0(root) groups=0(root) context=u:r:magisk:s0

adb shell su -c "magisk -v"
# 28.1:MAGISK:R
```

首次 `su` 会弹授权框，在头显上点“允许”即可（之后 adb shell 就一直有 root）。

---

## 5. 还原 / 救砖

**触发场景**：升级/误操作后无法开机、或想彻底恢复原厂。

1. 把第 1 步备份的 `boot_p4.img` 改名为 `flash.img`；
2. `adb push flash.img /sdcard/rootwork/flash.img`（如果能进 Android）；
3. 进 recovery → `apply update from adb` → `adb sideload ota/flash-boot-signed.zip`；
4. 屏幕 `MATCH` 后重启。

> 如果连 Android 都进不去：recovery 仍然可用（它由 p7 提供，我们没动过），照上面第 3 步操作即可。
> 注意 `flash-boot-signed.zip` 只会写 **p4（boot）**，不会碰 data/system，数据不会丢。

---

## 6. 故障排查

| 现象 | 原因 | 处理 |
|---|---|---|
| `E: Signature verification failed` | 包不是用 testkey 签的，或签名格式不对 | 用 `tools/sign_ota.py` 重签；先 `tools/verify_ota.py` 本地验一遍 |
| `E:Failed to find META-INF/com/android/metadata` | 包缺 metadata | 用 `tools/build_ota.py ... metadata.txt` 打包（本工具包已包含） |
| `E:Error in /sideload/package.zip (Status 255)` | update-binary 是 `#!/sbin/sh` 脚本，而 recovery 没有 `/sbin/sh` | 必须用本包的静态 ELF；或用 `prebuilt/` 里的二进制重新打包 |
| 屏幕没有 `R:` 行，但显示 `Install from ADB complete` | `ui_print` 格式写成了两行（必须是 `ui_print <文本>` 同一行），或参数 fd 取错（是 `argv[2]` 不是 `argv[1]`） | 用本包（已修正） |
| `R: mount /data failed` | 分区名不对 / 被占用 | 本包会自动回退到 `/dev/block/mmcblk0p1`；仍失败则说明分区表不同，先核对 `cat /proc/partitions` |
| 文件在 `/data` 里但 `adb` 读不到（Permission denied） | SELinux 标签：recovery 创建的文件是 recovery 类型，shell 读不了；`/data/local/tmp` 又反过来是 shell 类型、recovery 写不了 | 只能写到 `/data/media/0/...` 并 `chown 1023:1023`，让 FUSE 以 `sdcard_rw` 组暴露给 shell（本包已内置该处理） |
| `fastboot flash boot` 卡住 / `usb_read failed` | 该 U-Boot 的 fastboot 写 boot 会挂死 | 不要用 fastboot；用第 3 步的 recovery 直写 |
| `sys.oem_unlock_allowed` 为 0 / 空 | 没在开发者选项里打开 OEM 解锁 | 走第 0 步：隐藏设置 → 开发者选项 → 打开「OEM 解锁」 |
| `su` 一直转圈 / 超时 `Permission denied` | Magisk 授权弹窗无法显示（新 UI 兼容问题） | 换 **≤30.7** 的 Magisk 应用，或让应用版本与守护进程一致；或先在应用主界面 Superuser 里给 Shell 授权 |
| `mount` 返回 `-13 (EACCES)` | SELinux 拒绝；`/mnt` 不在允许列表 | 这是预期行为，本包只挂 `/data` |

---

## 7. 附录

### 7.1 OTA 整包签名格式（`signapk -w` 复刻要点）

```
文件尾部 6 字节 footer：
  [sig_start: u16 LE][0xFF][0xFF][comment_size: u16 LE]

comment 区 = [PKCS#7 DER][footer]
comment_size = len(PKCS#7) + 6
sig_start   = len(PKCS#7) + 6        （从文件末尾算起）

摘要范围 = 文件去掉最后 (comment_size + 2) 字节
         即：包含 EOCD 头 20 字节，但不含 comment-length 字段本身
```

PKCS#7 结构（`ContentInfo → SignedData`）里，`SignerInfo` **不能带 signedAttrs**：

```
SignerInfo ::= SEQUENCE {
  version INTEGER,
  sid SEQUENCE,                -- issuerAndSerial（内容不被校验，结构合法即可）
  digestAlgorithm SEQUENCE,    -- SHA-1: 1.3.14.3.2.26
  signatureAlgorithm SEQUENCE, -- rsaEncryption: 1.2.840.113549.1.1.1
  signature OCTET STRING       -- PKCS#1 v1.5 over DigestInfo(SHA-1)
}
```

recovery 的 `verifier.cpp` 只做四件事：读 footer → 校验 EOCD 魔数 → 对整个文件算 SHA → 从 PKCS#7 里抠出签名做 `RSA_verify`。所以证书、issuer、serial 都不参与校验。

**用哪个哈希**：由恢复镜像 `/res/keys` 里的 key 版本决定（v1/v2=SHA-1，v3/v4=SHA-256）。本机是 `e=3` 的 testkey，实测 **SHA-1（v1）** 通过；若你的机器签名失败，可把 `sign_ota.py` 最后一个参数改成 `sha256` 重试。

### 7.2 重新编译 update-binary

```cmd
clang --target=aarch64-linux-gnu -ffreestanding -nostdlib -static -O2 ^
      -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables ^
      -march=armv8-a -fuse-ld=lld -Wl,-e,_start -Wl,--build-id=none ^
      -o update-binary-dump helper_dump.c
```

产物特征（可用 `llvm-nm` / 读 ELF 头验证）：`ELF64`、`EM_AARCH64`、`ET_EXEC`、**无 `PT_INTERP`**、**无任何 libc 符号**。

关键点：
- 入口必须自己写（`_start` naked → `real_main(sp)`），因为裸 ELF 没有 C 运行时；
- 用 `svc #0` 直接调 `openat/read/write/mount/mkdirat/fchmodat/fchownat/sync/exit`；
- 打印诊断信息要遵循 `ui_print <文本>\n`（**同一行**）写到 `argv[2]` 这个 fd。

### 7.3 为什么要写 `/data/media/0/rootwork` 而不是 `/data/local/tmp`

recovery 进程（`u:r:recovery:s0`）在这台机器上的访问规则是“偏科”的：

| 路径 | recovery 可见 | shell（adb）可见 |
|---|---|---|
| `/data/local/tmp` | ❌ 写被拒（EACCES） | ✅ |
| `/data` 根、`/data/local` | ✅ 可写 | ❌ 文件标签不可读 |
| `/data/media/0`（=`/sdcard` 底层） | ✅ 可写 | ✅（需 `chown 1023:1023`） |
| `/cache` | ✅ | ❌（且开机时 init 会重置权限） |

所以“recovery 写、adb 读”的交集只有 `/data/media/0`，且必须把文件 `chown` 成 `media_rw(1023)`、`chmod 0660`，让 FUSE 层以 `sdcard_rw` 组展示出来。`setxattr` 重打标签（改 `security.selinux`）会被拒绝（EACCES），不要在这上面浪费时间。

### 7.4 本次使用的关键实测数据（便于比对）

- 原厂 boot：`kernel_size=12552816`、`ramdisk_size=2880121`、`page_size=2048`
- Magisk 补丁后：`ramdisk_size=2987129`（新增 `.backup/`、`overlay.d/sbin/`）
- 分区魔数：p4、p7 均为 `ANDROID!` 开头；p4 无 `sbin/recovery`，p7 有
- OTA 证书指纹：`a40da80a59d170caa950cf15c18c454d47a39b26989d8b640ecd745ba71bf5dc`
- recovery enforce：`1`；切 `u:r:su:s0` 被拒
