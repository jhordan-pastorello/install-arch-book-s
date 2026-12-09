# Install Arch Book S

Setup completo para **Samsung Galaxy Book S** (Intel Lakefield) rodando Arch Linux: workaround de tampa/suspensão **e** o caminho de vídeo/display nativo com i915 + Mesa.

> **Tampa:** fechar a tampa **suspende de verdade**. O sinal não chega ao kernel pelos caminhos
> normais, mas o hub de sensores da Intel (ISH) tem um sensor HID chamado **"Lid Closed Detection
> Sensor"**, desligado por padrão. O serviço `galaxybook-lidd` liga esse sensor e, a cada mudança,
> chama o mesmo `_DSM` ACPI que o driver do Windows usa (`\_SB.PCI0.ISHD`, função 2). Isso atualiza
> o `LID0` e o logind suspende. Nada disso altera o kernel ou o UFS HS-G3/DKMS.

## Status geral: suspensão, vídeo e hardware

| Área | Item | Status | Detalhe |
| --- | --- | --- | --- |
| Kernel | Versão `7.3.6-arch1-1` | ✅ Mantido | sem atualização ou troca de kernel |
| Kernel | Headers + DKMS | ✅ Funciona | módulo `acpi_call` compila e carrega |
| Armazenamento | UFS HS-G3 / DKMS | ✅ Mantido | estratégia do `lakefield-kernel-fixes` não aplicada |
| Suspensão | Botão power | ✅ Funciona | `Power key pressed short` → `suspend` |
| Suspensão | Inatividade do GNOME | ✅ Funciona | 900 s na AC |
| Suspensão | `galaxybook-lidctl close` | ✅ Funciona | ACPI `_DSM` → `Lid closed` → logind → s2idle |
| Suspensão | `galaxybook-lidctl open` | ✅ Funciona | restaura `LSTE=1` / `Lid open` |
| Suspensão | `galaxybook-lidctl status` | ✅ Funciona | lê `/proc/acpi/button/lid/LID0/state` |
| Suspensão | Hook de resume | ✅ Funciona | devolve `lid=open` após acordar |
| Suspensão | Acordar por teclado/rede | ✅ Funciona | s2idle acorda por interrupção normal |
| Tampa | Evento físico ao fechar | ❌ Não funciona | nenhum sinal chega ao kernel |
| Tampa | `HandleLidSwitch=suspend` | ⚠️ Configurado, sem efeito | logind espera um evento que nunca acontece |
| Tampa | Acordar ao abrir | ❌ Não funciona | sem entrada `LID` em `/proc/acpi/wakeup` |
| Vídeo | Painel interno DSI | ✅ Funciona | `card1-DSI-1 = connected`, `i915drmfb` |
| Vídeo | Backlight | ✅ Funciona | `intel_backlight`, `1963/6400`, `bl_power = 0` |
| Vídeo | i915 nativo | ✅ Funciona | patches incluídos neste repo; ver [issue](https://github.com/franke7777/galaxy-book-s-linux/issues/1) e [gist](https://gist.github.com/jhordan-pastorello/2e39783bce1c770310b8ad96823d341b) |
| Vídeo | Mesa / `LKF GT2` | ✅ Funciona | ID real `0x9840`, sem bind mount de ID falso |
| Vídeo | Suspend/resume com i915 | ✅ Funciona | mesmo boot ID, 0 erros de I/O no UFS |
| Vídeo | Display externo DP/HDMI | ⚠️ Não testado | não houve teste físico nesta sessão |
| Vídeo | Tela apaga ao fechar a tampa | ⚠️ EC/firmware | acontece, mas sem notificação ao Linux |
| Câmera | Câmera frontal (Hi-1A1 + IPU Lakefield) | ✅ Funciona | driver novo por engenharia reversa; libcamera + PipeWire; ver [`camera/`](camera/README.md) |
| Câmera | Firefox / Meet | ✅ Funciona | `media.webrtc.camera.allow-pipewire = true`; ~24 fps, debayer na GPU |
| Digital | Leitor CanvasBio CB2100 (SPI) | ✅ Funciona | driver novo `canvasbio_spi` por engenharia reversa + motor de comparação do projeto CB2000; ver [`fingerprint/`](fingerprint/README.md) |
| Digital | Cadastro / verificação / sudo / desbloqueio | ✅ Funciona | 15 toques; dedo certo 6/6 aceito, outros dedos 6/6 recusados; desbloqueia a tela do Noctalia (niri) |
| Digital | Primeira entrada no GDM | ⚠ Só senha | o GNOME 51 só usa a digital para desbloquear (o chaveiro precisa da senha) |
| Áudio | Fone de ouvido | ✅ Funciona | driver HDA comum com o ID do Lakefield ensinado como Ice Lake; ver [`audio/`](audio/README.md) |
| Áudio | Alto-falantes | ✅ Funciona | estéreo com 4 amplificadores ligados pelo codec (`book-s-alc298.fw`); testado após reiniciar; ver [`audio/`](audio/README.md) |
| Áudio | Microfone embutido | ✅ Funciona | modo DSP (`avs` + firmware SST do Windows); o `DMIC Volume` começava em 0; ver [`audio/`](audio/README.md) |
| Entrada | Teclado / touchpad / mouse | ⚠️ Enumerados | presentes como `event9`, `event13`, `event14` |
| Entrada | Botão power | ✅ Funciona | também usado para acordar do s2idle |
| Rede | Wi-Fi `wlp1s0` | ✅ Funciona | SSH e ciclos suspend/resume observados |
| Rede | Bluetooth | ✅ Funciona | pareado e conectado ao celular `realme C71` (`8C:93:8B:67:4A:18`) |
| Sensores | ISH / `hid_sensor_custom` | ⚠️ Carregado, sem evento de tampa | valores estáticos ao abrir/fechar |
| Sensores | Camera lens cover (`event6`) | ⚠️ Sem eventos | switch enumerado, mas não dispara |

## Ambiente testado

| Item | Valor |
| --- | --- |
| Aparelho | Samsung Galaxy Book S (`NP767XCM`, `767XCL`, BIOS `P07AJD`) |
| Kernel | `7.3.6-arch1-1` |
| Distribuição | Arch Linux |
| Desktop | GNOME Wayland 51.1 (s2idle) |
| Secure Boot | desligado |
| UFS | HS-G3 via DKMS, intacto |

## Estrutura do repositório

```
install-arch-book-s/
├── README.md                 este arquivo
├── DIAGNOSTICS.md            evidências do diagnóstico da tampa
├── LICENSE                   MIT
├── install-all.sh            instalador completo (tampa + vídeo)
├── uninstall-all.sh          remove tudo
├── install.sh                só tampa/suspensão
├── uninstall.sh              remove só tampa/suspensão
├── files/                    source e arquivos do acpi_call/helper
├── video/                    pacote completo de vídeo/display
├── camera/                   câmera frontal: drivers, libcamera, PipeWire, serviço de boot
├── fingerprint/              leitor de digital CB2100: driver libfprint, recompilação automática
└── audio/                    áudio: alto-falantes, fone e microfone embutido
    ├── README.md
    ├── docs/                 instalação manual, testes e status da câmera
    ├── patches/              patches i915 0001–0007, Mesa 0008 e patch único
    ├── configs/              modprobe, udev, GRUB e gsettings
    └── scripts/              install-video, build i915, build Mesa, verify, rollback
```

## Instalação completa

É isso que qualquer pessoa precisa fazer:

```bash
git clone https://github.com/jhordan-pastorello/install-arch-book-s.git
cd install-arch-book-s
sudo ./install-all.sh
```

O `install-all.sh` executa, em ordem:

1. `install.sh` — `acpi_call` via DKMS, `galaxybook-lidctl`, hook de resume e drop-in do logind.
2. `video/scripts/install-video.sh` — patches do i915, build do módulo no aparelho, rebuild do Mesa, configurações de GRUB/modprobe/udev, `depmod`, `mkinitcpio` e `grub-mkconfig`.

Pré-requisitos para a etapa de vídeo:

- kernel `7.3.6-arch1-1` com headers instalados;
- Secure Boot desligado;
- `books-ufs` DKMS já funcionando;
- pendrive Arch ao lado, capaz de montar o eUFS, e backup do `/etc/default/grub`.

> **Nunca reinicie com sysrq neste aparelho.** Use sempre `systemctl reboot`.

Depois da instalação:

```bash
systemctl reboot
sudo galaxybook-lidctl status
sudo ./video/scripts/verify.sh
```

### Câmera frontal

A câmera tem instalador próprio, porque precisa do firmware do Windows (não redistribuível).
Veja [`camera/README.md`](camera/README.md):

```bash
sudo ./camera/scripts/install-camera.sh
```

### Leitor de digital

O driver vai dentro do libfprint, que é recompilado sozinho (gancho do pacman) quando o pacote
oficial é atualizado. Veja [`fingerprint/README.md`](fingerprint/README.md):

```bash
sudo ./fingerprint/scripts/install-fingerprint.sh --sudo
fprintd-enroll
```

### Áudio (alto-falantes, fone e microfone)

Para o microfone embutido use o modo DSP (`install-audio-dsp.sh`). Veja
[`audio/README.md`](audio/README.md):

```bash
sudo ./audio/scripts/install-audio-dsp.sh ~/Downloads/dsp_fw_release.bin   # tudo, inclusive microfone
# ou, sem microfone embutido e sem firmware do Windows:
sudo ./audio/scripts/install-audio.sh
```

### Instalar apenas uma parte

```bash
sudo ./install.sh                         # só tampa/suspensão
sudo ./install-all.sh --lid-only          # equivalente
sudo ./video/scripts/install-video.sh     # só vídeo/display
```

Se você já tem o kernel `v7.3.6` baixado:

```bash
sudo ./video/scripts/install-video.sh --kernel-src /caminho/para/linux-7.3.6
```

Para não responder perguntas (apenas se você já tem backup):

```bash
sudo ./install-all.sh --yes
```

## Uso da tampa

```bash
sudo galaxybook-lidctl status
sudo galaxybook-lidctl close   # seta LSTE=0, notifica LID0, logind suspende
sudo galaxybook-lidctl open    # seta LSTE=1, restaura "tampa aberta"
```

Após o resume, o hook devolve automaticamente o estado para `open`, então o próximo `close` funciona de novo. A máquina suspende imediatamente após `close`; acorde com o botão power ou teclado.

## Verificação rápida

```bash
# Tampa/suspensão
cat /proc/acpi/button/lid/LID0/state
journalctl --since '-5 min' --no-pager | grep -iE 'Lid closed|Suspending|suspend entry|suspend exit'
dkms status | grep acpi_call
lsmod | grep acpi_call

# Vídeo
cat /sys/class/graphics/fb0/name
cat /sys/class/drm/card1-DSI-1/status
cat /sys/class/backlight/intel_backlight/brightness
modinfo -F srcversion i915
sudo ./video/scripts/verify.sh
```

## Desinstalação e rollback

```bash
sudo ./video/scripts/rollback.sh   # desfaz só vídeo/display
systemctl reboot

sudo ./uninstall.sh                # remove só tampa/suspensão

sudo ./uninstall-all.sh            # remove tudo
systemctl reboot
```

O rollback de vídeo restaura o `i915.ko.zst.orig`, o `libgallium-*.so.orig`, o GRUB e o modprobe. O UFS e o kernel nunca são alterados.

## Por que fechar a tampa não funciona automaticamente

Diagnósticos feitos no aparelho:

- `/proc/acpi/button/lid/LID0/state` fica `open` mesmo com a tampa fechada.
- Nenhum evento em `event0` (Lid Switch), `event4` (Intel HID events),
  `event6` (camera lens cover), `event8` (gpio-keys) ou `hidraw3` (ISH).
- Backlight, `bl_power`, conector DSI e valores do sensor ISH ficam constantes.
- A DSDT `_LID` depende de `HALL` e retorna `LIDS` vinda de `ISHD.LSTE`.
  `HALL`, `LIDS` e `LSTE` não mudam ao fechar fisicamente.
- `/proc/acpi/wakeup` não tem entrada `LID`.

O apagamento da tela perto do fechamento total é feito pelo EC/firmware sem notificar o Linux.
Seria preciso um conserto de EC/BIOS ou de um driver do kernel para ter suspensão real por tampa.
Os detalhes estão em [DIAGNOSTICS.md](DIAGNOSTICS.md).

## Links relacionados

- [Issue original](https://github.com/franke7777/galaxy-book-s-linux/issues/1)
- [Gist original da contribuição de vídeo](https://gist.github.com/jhordan-pastorello/2e39783bce1c770310b8ad96823d341b)
- [Documentação detalhada de vídeo](video/docs/INSTALL.md)
- [Resultados dos testes](video/docs/TEST-RESULTS.md)
- [Estado da câmera interna](video/docs/CAMERA-STATUS.md)

## Licença

MIT — veja [LICENSE](LICENSE). Os patches de kernel/Mesa mantêm as licenças upstream (GPL-2.0-only).
