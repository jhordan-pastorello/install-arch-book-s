# Diagnostics

Evidence collected on the Samsung Galaxy Book S running `7.3.6-arch1-1`.

## Kernel-visible signals that do NOT change on physical lid close

| Source | Result |
| --- | --- |
| `/proc/acpi/button/lid/LID0/state` | Always `open` |
| `/dev/input/event0` (Lid Switch) | No events |
| `/dev/input/event4` (Intel HID events) | No events |
| `/dev/input/event6` (camera lens cover) | No events |
| `/dev/input/event8` (gpio-keys) | No events |
| `/dev/hidraw3` (ISH sensor hub) | No reports |
| Backlight / `bl_power` / DSI connector | Constant |
| ISH sensor sysfs values | Constant |
| `HALL`, `LIDS`, `LSTE` via `acpi_call` | Constant |
| `/proc/acpi/wakeup` | No `LID` entry |

The screen turns off near full close, but that is handled by EC/firmware without a Linux notification.

## ACPI path that DOES work

Decoded DSDT:

```asl
Method (_LID, 0, NotSerialized)
{
    If (!HALL) { Return (One) }
    Else {
        GLID (LIDS)
        Return (LIDS)
    }
}

Method (UNLS, 0, Serialized)
{
    LIDS = ^^PCI0.ISHD.LSTE
    Notify (LID0, 0x80) // Status Change
}
```

`HIDW()` handles `_DSM` Arg2 == 2:

```asl
\_SB.PCI0.ISHD.LSTE = Arg3
\_SB.LID0.UNLS()
```

UUID: `1730e71d-e5dd-4a34-be57-4d76b6a2fe37`
ACPI buffer bytes (little endian): `1de73017dde5344abe574d76b6a2fe37`

Calling:

```text
\_SB.PCI0.ISHD._DSM b1de73017dde5344abe574d76b6a2fe37 0 2 0
```

sets `LSTE=0`, produces `Lid closed` in journald and suspends through logind.
Arg3 = `1` restores `open`.

## acpi_call patch

The upstream `mkottman/acpi_call` source needs two changes for modern kernels:

1. Include `<linux/acpi.h>` instead of `<acpi/acpi.h>`.
2. Use `struct proc_ops` with `.proc_read` / `.proc_write` instead of `struct file_operations`.

The vendored `files/acpi_call.c` already contains these fixes.

## Related notes

- Power button suspend works.
- GNOME idle suspend works.
- s2idle wakes on normal interrupts (keyboard/network), not specifically on lid open.
- Kernel version, UFS HS-G3/DKMS and display stack were left untouched.
