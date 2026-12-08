# Resultados dos testes

Todas as observações abaixo vêm de um Samsung Galaxy Book S (`NP767XCM`, modelo `767XCL`, BIOS `P07AJD`, 2020), Secure Boot desligado, Arch Linux, kernel `7.3.6-arch1-1`.

## Ambiente

```
$ uname -r
7.3.6-arch1-1

$ cat /proc/cmdline
BOOT_IMAGE=/vmlinuz-linux root=UUID=... rw loglevel=3 \
  intel_idle.max_cstate=1 i915.enable_dc=0
# (testes originais; veja "C-states livres" abaixo para o padrão atual)

$ gcc --version | head -1
gcc (GCC) 16.2.1 20260814

$ pacman -Q mesa mutter gnome-shell
mesa 1:26.3.1-3
mutter 51.1-1
gnome-shell 1:51.1-1
```

O módulo precisa ser compilado **no aparelho**. Um módulo compilado localmente com outro GCC (15.2.0) foi rejeitado na carga com `Exec format error` / `Invalid relocation target`, mesmo com `vermagic` aparentemente correto. Compilar contra `/usr/lib/modules/$(uname -r)/build` com o compilador do próprio aparelho funciona.

## Display após o boot

```
$ cat /sys/class/graphics/fb0/name
i915drmfb

$ cat /sys/class/drm/card1-DSI-1/status
connected

$ cat /sys/class/backlight/intel_backlight/max_brightness
6400

$ cat /sys/class/backlight/intel_backlight/brightness
1964

$ cat /sys/module/i915/srcversion
98A8930E0CA242F59287F68
$ modinfo -F srcversion i915
98A8930E0CA242F59287F68
```

`glxinfo`/Mesa identificam a GPU como `LKF GT2` (`8086:9840`). Um teste GBM rápido reporta `GBM_OK backend=drm`. O log do GNOME Shell mostra:

```
Created gbm renderer for '/dev/dri/card1'
Obtained a high priority EGL context
```

O usuário confirmou visualmente que o GNOME Wayland é renderizado corretamente no painel interno. O Sway foi removido deste sistema de teste; nenhum dos patches depende do compositor.

## dmesg

Contadores em um boot limpo, antes de qualquer ciclo de suspensão:

```
VBT claims ........................... 0
Unclaimed read from register ......... 0
Combo PHY A HW state changed ......... 0
I/O error, dev sda ................... 0
```

Antes do patch 0005, `VBT claims ... 0x61204` crescia para 452 entradas durante o boot. Trocar `MISSING_CASE(val); fallthrough;` por um `default` explícito em `icl_procmon_values()` removeu toda a inundação de logs (e também removeu o risco de opcode inválido UD1 que o `WARN_ON` constantemente verdadeiro do `MISSING_CASE` cria com GCC 16).

Dois avisos únicos permanecem no boot e são pré-existentes (também aparecem em boots antigos, antes desta mudança e antes da suspensão):

```
WARNING: display/intel_display_power_well.c:444 gen9_wait_for_power_well_fuses
WARNING: display/intel_display.c:7919 assert_port_valid  ("Platform does not support port E")
```

Além de conflitos de OpRegion ACPI do firmware de 2020. Eles não se repetem e não afetam o display. Silenciá-los exigiria mais patches no driver, sem ganho funcional.

## Suspend / resume

Testado com a mitigação ativa e runtime PM desligado:

```
PM: suspend entry (s2idle)   Nov 29 14:47:19 2026
PM: suspend exit             Nov 29 14:49:00 2026
```

- `boot_id` não mudou (`a2dba5fd-ab20-46e7-a493-6062d7f5ac3c`), ou seja, foi um resume real, não um reboot.
- `journalctl --list-boots` mostra um único boot contínuo através do ciclo.
- Após o resume: `fb0 = i915drmfb`, DSI `connected`, backlight `6400`, `I/O error, dev sda = 0`.
- Wi-Fi e o filesystem root em UFS continuaram utilizáveis.

Uma mensagem `Unclaimed read` e uma `Combo PHY A HW state changed` aparecem **uma vez durante o ciclo suspend/resume**. São registradas pelo caminho de power down/up do DSI e não impedem um resume bem-sucedido. Não estão presentes em um boot simples.

`rtcwake` não pode ser usado como fonte automática de wake nesta máquina: `rtc0` é `acpi-tad` e não tem o atributo sysfs `wakealarm`, então `rtcwake -m mem -s 30` falha com `set rtc wake alarm failed: Invalid argument`. Isso coincide com `docs/power.md` do repositório original.

## UFS

O driver UFS, o pacote DKMS e o limite HS-G3 não foram alterados. Nenhuma entrada `I/O error, dev sda` apareceu em nenhum dos boots ou ciclos acima.

## C-states livres (sem `intel_idle.max_cstate=1`)

Instalação limpa no mesmo modelo (`NP767XCM-K01BR`), kernel `7.3.6-arch1-1`, niri 26.04 + Noctalia,
perfil `balanced`, Wi-Fi ligado, brilho em 50% (`3200/6400`), aparelho parado na bateria,
média de 48 leituras de `power_now` em 4 minutos.

| Parâmetro | C-states usados | Consumo parado | Autonomia estimada (34,6 Wh) |
| --- | --- | --- | --- |
| `intel_idle.max_cstate=1` | só `C1_ACPI` | 4,64 W | ~7,5 h |
| sem a trava | `C1_ACPI`, `C2_ACPI` (MWAIT `0x31`), `C3_ACPI` (MWAIT `0x60`) | 3,50 W | ~9,9 h |

Sem a trava, cada núcleo passou ~98% do tempo parado em `C3_ACPI`.

Suspensão `s2idle` sem a trava: 7 ciclos (34 s, 59 s, 60 s, 62 s, 67 s, 68 s e 5 min 27 s),
todos voltaram com display, teclado/touchpad I2C e UFS sem erros. O aviso
`Combo PHY A HW state changed unexpectedly` aparece ao voltar nos dois modos, com ou sem a trava.

