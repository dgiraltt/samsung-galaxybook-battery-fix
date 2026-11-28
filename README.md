# samsung-galaxybook-battery-fix

A lightweight **kernel-space fix (DKMS module + upstream Linux patch)** for Samsung Galaxy Book laptops where **Linux fails to detect the battery (`BAT1`) and AC adapter (`ADP1`) when cold-booted without the charger plugged in**.

## The Problem

On affected Samsung Galaxy Book models (confirmed on Galaxy Book4 Ultra `960XGL` through BIOS `P11ALX`, and reported across the Galaxy Book4 lineup):

* **Cold boot unplugged (battery ≥ 30%):** `/sys/class/power_supply/` contains no `BAT1` and no `ADP1` (only `ucsi-source-psy-*`), so desktop environments show no battery icon, percentage, or low-battery warnings.
* **Cold boot plugged in:** `BAT1` and `ADP1` are detected normally and continue working after unplugging.

### Root Cause (from DSDT Analysis)

1. During early boot, when Linux runs `H_EC._REG(3, 1)` while unplugged with battery ≥ 30% (`B1RR >> 8 >= 0x1E`), the firmware fakes AC power (`PWRS = 1`) and sets `WDC0 = 0x81` (unless an unused EC byte `LINX` at offset `0x75` is `1`).
2. While `WDC0 == 0x81` and `ACEX != PWRS`, both `ADP1._STA` and `BAT1._STA` return `0` (not present). Linux's initial ACPI bus scan skips both devices and clears `adev->flags.visited` (`acpi_device_enumerated(adev) == false`).
3. Shortly afterward (~2–10 s into boot), either `samsung-galaxybook`'s first `CSFI`/`CSXI` ACPI call on `SAM0430` (`\_SB.SCAI`) or EC query `_Q74` invokes `H_EC.MBFD(1)`, which clears `WDC0`, restores `PWRS`, and emits `Notify(ADP1, 1)` and `Notify(BAT1, 1)` (`Device Check`).
4. Linux's `acpi_device_hotplug()` ignores `Device Check` notifications for devices without hotplug scan handlers, leaving `ADP1` and `BAT1` permanently unenumerated.

## How This Fix Works

Instead of loading a dummy SSDT via `acpi_configfs` from userspace (which requires disabling Secure Boot / kernel lockdown), **`galaxybook_battery_fix`** solves this directly in kernel space:

1. Auto-loads on Samsung laptops via DMI (`SAMSUNG ELECTRONICS CO., LTD.`).
2. Checks standard ACPI **`ACPI0003`** (AC) and **`PNP0C0A`** (battery) handles for `!acpi_device_enumerated(adev)`.
   * On plugged-in boots or unaffected Samsung models, both devices are already enumerated and the module exits as a zero-cost no-op.
3. If either device was skipped at boot, hooks `ACPI_SYSTEM_NOTIFY` (`Device Check` / `Bus Check`) plus a bounded startup check, and calls `acpi_bus_scan(handle)` under `acpi_scan_lock` once `_STA` reports `ACPI_STA_DEVICE_PRESENT`.
4. `ADP1`, `BAT1`, and `samsung-galaxybook`'s battery charge-threshold extension bind natively ~3 seconds into boot—before the desktop environment starts.

### Advantages over Userspace Workarounds
* **Pure kernel space:** No `acpi_configfs`, no dummy SSDT, no systemd timer.
* **Secure Boot / lockdown friendly:** Works with kernel lockdown enabled once signed (MOK) or merged upstream.
* **Works across all Galaxy Book models:** Uses standard ACPI HIDs (`ACPI0003`, `PNP0C0A`) and `_STA` with no hardcoded EC offsets or model-specific registers.
* **Clang & GCC kernel compatible:** Auto-detects `CONFIG_CC_IS_CLANG=y` (e.g., CachyOS Clang/LTO kernels) vs. GCC kernels in `dkms.conf` and `Makefile`.

---

## Installation (DKMS)

### Prerequisites
Install `dkms` and the kernel headers for your running kernel (Linux **5.18+** required):

* **Arch / CachyOS:** `sudo pacman -S --needed dkms linux-headers` *(or `linux-cachyos-headers`)*
* **Fedora:** `sudo dnf install dkms kernel-devel`
* **Ubuntu / Debian / Pop!_OS:** `sudo apt install dkms linux-headers-$(uname -r)`
* **openSUSE:** `sudo zypper install dkms kernel-default-devel`

> **Secure Boot:** If Secure Boot is enabled, make sure your DKMS MOK signing key is enrolled so the kernel accepts the module (unlike `acpi_configfs` workarounds, this module works under Secure Boot / kernel lockdown once signed).
>
> **NixOS / Immutable distros:** DKMS isn't used on NixOS, but `galaxybook_battery_fix.c` + `Makefile` can be built directly via `boot.extraModulePackages`.

### Install
```bash
git clone https://github.com/<your-username>/samsung-galaxybook-battery-fix.git
cd samsung-galaxybook-battery-fix
sudo bash install.sh
```

Then test with a **full shutdown**, unplug the charger (with battery ≥ 30%), and power on.

### Verify
```bash
dkms status galaxybook-battery-fix
dmesg | grep -iE 'galaxybook_battery_fix|ACPI: battery|ACPI: AC'
ls /sys/class/power_supply/
```

On an unplugged cold boot you should see:
```text
galaxybook_battery_fix: ACPI0003 was not enumerated at boot, hooking rescan
galaxybook_battery_fix: PNP0C0A was not enumerated at boot, hooking rescan
ACPI: AC: AC Adapter [ADP1] (off-line)
galaxybook_battery_fix: rescanned ACPI0003 (_STA=0x1f, ret=0)
galaxybook_battery_fix: rescanned PNP0C0A (_STA=0x1f, ret=0)
ACPI: battery: Slot [BAT1] (battery present)
```

### Uninstall
```bash
sudo bash uninstall.sh
```

---

## Tested Hardware & Feedback

### Verified Configuration
* **Laptop:** Samsung Galaxy Book4 Ultra (`960XGL` / `NP960XGL-XG1BR`)
* **BIOS:** `P11ALX.490.260826.06` (08/26/2026)
* **Distribution:** CachyOS (KDE Plasma)
* **Kernels:**
  * `7.3.6-3-cachyos` (Clang/LTO) — **cold-boot tested unplugged** (`ADP1` & `BAT1` detected natively ~3.2s into boot, `samsung_galaxybook` battery hook attached)
  * `6.18.65-1-cachyos-lts` (GCC) — build verified

### Help Us Test Other Galaxy Book Models & Distros!
Because this module relies only on standard ACPI (`ACPI0003`, `PNP0C0A`, `_STA`) and matches all `SAMSUNG ELECTRONICS CO., LTD.` laptops, it is designed to work across the wider Samsung Galaxy Book lineup (Book2 / Book3 / Book4 / Book5 — base, Pro, 360, Ultra) and across Linux distributions.

**If you try this on your Galaxy Book, please open an issue or discussion with your results** (whether it worked or not!), including the output of:

```bash
cat /sys/class/dmi/id/product_name /sys/class/dmi/id/bios_version
uname -r
ls /sys/class/power_supply/
sudo dmesg | grep -iE 'galaxybook_battery_fix|ACPI: battery|ACPI: AC'
```

Your reports will help verify compatibility across models and support submitting the patch upstream to the mainline Linux kernel.

---

## Upstream Linux Kernel Patch

An upstream-ready patch against mainline `drivers/platform/x86/samsung-galaxybook.c` is included in [`upstream-patch/`](upstream-patch/). Because `samsung-galaxybook`'s `galaxybook_acpi_init()` triggers `CSFI`/`CSXI` (which invokes `H_EC.MBFD(1)` on `SAM0430`), rescanning any unenumerated `ACPI0003`/`PNP0C0A` handles via a `devm_work_autocancel()` work item right after `galaxybook_acpi_init()` fixes the issue natively with zero out-of-tree modules and zero risk of `acpi_scan_lock` deadlocks.

## Credits

* **[vraciul52/galaxybook-battery-rescan](https://github.com/vraciul52/galaxybook-battery-rescan)** for the initial DSDT investigation (`WDC0`/`MBFD`/`LINX`) and `acpi_configfs` workaround.
* **Joshua Grisham** for the mainline Linux `samsung-galaxybook` platform driver.

## License

GPL-2.0 — see [LICENSE](LICENSE).
