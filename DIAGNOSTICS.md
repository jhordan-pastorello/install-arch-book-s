# Diagnósticos

Evidências coletadas no Samsung Galaxy Book S com `7.3.6-arch1-1`.

## Sinais visíveis para o kernel que NÃO mudam ao fechar a tampa fisicamente

| Fonte | Resultado |
| --- | --- |
| `/proc/acpi/button/lid/LID0/state` | Sempre `open` |
| `/dev/input/event0` (Lid Switch) | Nenhum evento |
| `/dev/input/event4` (Intel HID events) | Nenhum evento |
| `/dev/input/event6` (camera lens cover) | Nenhum evento |
| `/dev/input/event8` (gpio-keys) | Nenhum evento |
| `/dev/hidraw3` (sensor hub ISH) | Nenhum report |
| Backlight / `bl_power` / conector DSI | Constantes |
| Valores do sensor ISH via sysfs | Constantes |
| `HALL`, `LIDS`, `LSTE` via `acpi_call` | Constantes |
| `/proc/acpi/wakeup` | Sem entrada `LID` |

A tela apaga perto do fechamento total, mas isso é tratado pelo EC/firmware sem notificação ao Linux.

## Caminho ACPI que FUNCIONA

DSDT decodificada:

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

`HIDW()` trata o `_DSM` com Arg2 == 2:

```asl
\_SB.PCI0.ISHD.LSTE = Arg3
\_SB.LID0.UNLS()
```

UUID: `1730e71d-e5dd-4a34-be57-4d76b6a2fe37`
Buffer ACPI em bytes (little endian): `1de73017dde5344abe574d76b6a2fe37`

Chamando:

```text
\_SB.PCI0.ISHD._DSM b1de73017dde5344abe574d76b6a2fe37 0 2 0
```

seta `LSTE=0`, gera `Lid closed` no journald e suspende via logind.
Com Arg3 = `1`, restaura para `open`.

## Patch do acpi_call

O source original do `mkottman/acpi_call` precisa de duas mudanças em kernels recentes:

1. Incluir `<linux/acpi.h>` em vez de `<acpi/acpi.h>`.
2. Usar `struct proc_ops` com `.proc_read` / `.proc_write` em vez de `struct file_operations`.

O `files/acpi_call.c` incluído já contém essas correções.

## Observações

- Suspensão pelo botão power funciona.
- Suspensão por inatividade do GNOME funciona.
- s2idle acorda com interrupções normais (teclado/rede), não especificamente com a tampa.
- Versão do kernel, UFS HS-G3/DKMS e stack de display foram mantidos.
