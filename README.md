# Install Arch Book S

Arch Linux setup helpers for the **Samsung Galaxy Book S** (Intel Lakefield), focused on the lid/suspend behavior.

> **Read this first:** on this machine the physical lid switch does **not** generate any kernel-visible event.
> Closing the lid turns the panel off at EC/firmware level, but `/proc/acpi/button/lid/LID0/state`,
> input devices, backlight, DRM and the ISH sensor values all stay unchanged. Therefore automatic
> suspend on physical lid close is **not possible** here without firmware/EC support.
>
> What this repository provides is a reliable way to drive the **same logind lid-suspend path**
> on demand through ACPI, plus everything needed to survive suspend/resume and kernel updates.

## What is included

- Patched `acpi_call` kernel module (DKMS) for recent Arch kernels.
- `galaxybook-lidctl` — sets the ACPI lid state to open/closed.
- A systemd sleep hook that restores the lid state to "open" after resume.
- A systemd-logind drop-in that requests suspend on lid events.
- Installer and uninstaller.

## Tested environment

| Item | Value |
| --- | --- |
| Device | Samsung Galaxy Book S |
| Kernel | `7.3.6-arch1-1` |
| Distro | Arch Linux |
| Desktop | GNOME (s2idle) |
| UFS / display | untouched |

## Install

```bash
git clone https://github.com/jhordan-pastorello/install-arch-book-s.git
cd install-arch-book-s
sudo ./install.sh
```

The installer:

1. Checks that matching kernel headers are available (it does **not** upgrade the kernel).
2. Installs/builds `acpi_call` via DKMS from the vendored, patched source.
3. Loads the module at boot through `/etc/modules-load.d/acpi_call.conf`.
4. Installs `/usr/local/bin/galaxybook-lidctl`.
5. Installs `/usr/lib/systemd/system-sleep/galaxybook-lid`.
6. Installs `/etc/systemd/logind.conf.d/10-lid.conf` and reloads logind.

No UFS, display, i915 or kernel-version changes are made.

## Usage

```bash
sudo galaxybook-lidctl status
sudo galaxybook-lidctl close   # sets LSTE=0, notifies LID0, logind suspends
sudo galaxybook-lidctl open    # sets LSTE=1, restores "lid open"
```

After resume, the sleep hook runs `galaxybook-lidctl open` automatically, so the next
`close` call works again.

> The machine will suspend immediately after `close`. Wake it with the power button or
> keyboard as usual.

## Verification

```bash
cat /proc/acpi/button/lid/LID0/state
journalctl --since '-5 min' --no-pager | grep -iE 'Lid closed|Suspending|suspend entry|suspend exit'
dkms status | grep acpi_call
lsmod | grep acpi_call
```

## Uninstall

```bash
sudo ./uninstall.sh
```

This removes the module, helper, sleep hook, logind drop-in and DKMS entry. It does not
change the kernel, UFS or display configuration.

## Why automatic lid close does not work

Diagnostics performed on the device:

- `/proc/acpi/button/lid/LID0/state` stays `open` with the lid physically closed.
- No events from `event0` (Lid Switch), `event4` (Intel HID events),
  `event6` (camera lens cover), `event8` (gpio-keys) or `hidraw3` (ISH).
- Backlight, `bl_power`, DSI connector status and ISH sensor sysfs values stay constant.
- DSDT `_LID` gates on `HALL` and returns `LIDS` from `ISHD.LSTE`.
  `HALL`, `LIDS` and `LSTE` do not change on physical close.
- `/proc/acpi/wakeup` has no `LID` entry.

The panel-off behavior near full close is handled by EC/firmware without notifying Linux.
A future EC/BIOS or kernel driver fix would be required for true automatic lid suspend.

## License

MIT — see [LICENSE](LICENSE).
