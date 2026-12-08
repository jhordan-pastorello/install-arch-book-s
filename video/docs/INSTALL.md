# Instalação, verificação e rollback do vídeo

Estes são os passos usados no aparelho testado: Arch Linux, kernel `7.3.6-arch1-1`, Secure Boot desligado e `books-ufs` DKMS já funcionando.

> **Antes de começar:** tenha um pendrive Arch ao lado, capaz de montar o eUFS.
> Em caso de falha, use o GRUB com `module_blacklist=i915` para cair no `simpledrm`.
> **Nunca reinicie com sysrq neste aparelho** — use `systemctl reboot`.

## Caminho recomendado (automático)

A partir da raiz do repositório:

```bash
sudo ./install-all.sh
```

Ou, se você já instalou a parte de tampa/suspensão e quer só o vídeo:

```bash
sudo ./video/scripts/install-video.sh
```

Se você já tem a árvore do kernel `v7.3.6` baixada e quer economizar o download:

```bash
sudo ./video/scripts/install-video.sh --kernel-src /caminho/para/linux-7.3.6
```

O script confirma os pré-requisitos, faz backups, aplica os patches, compila o i915 no próprio aparelho, reconstrói o pacote Mesa `26.3.1-3`, instala as configurações e atualiza GRUB/initramfs/udev. Ele **não reinicia sozinho**.

Depois:

```bash
systemctl reboot
sudo ./video/scripts/verify.sh
```

## Caminho manual (equivalente)

Use isso se quiser ver/controlar cada etapa. Todos os caminhos abaixo são relativos à raiz do repositório clonado.

### 1. Aplicar os patches

Kernel limpo na versão `v7.3.6`:

```bash
cd linux-7.3.6
for p in /caminho/do/repo/video/patches/000[1-7]-*.patch; do
  patch -p1 < "$p"
done
```

Mesa `26.3.1`:

```bash
cd mesa-26.3.1
patch -p1 < /caminho/do/repo/video/patches/0008-mesa-iris-add-lakefield-9840.patch
```

O arquivo `video/patches/i915-lakefield-native-display-v7.3.6.patch` é o mesmo que `0001`–`0007` reunidos; use um ou outro, não ambos.

### 2. Compilar e instalar o i915

O módulo precisa ser compilado **no aparelho**, com o compilador do kernel em uso. Copie o diretório `drivers/gpu/drm/i915` **fisicamente** para a árvore de headers — um symlink quebra os includes relativos do Makefile:

```bash
KVER=$(uname -r)
B=/usr/lib/modules/$KVER/build
M=$B/drivers/gpu/drm/i915

sudo cp -a /caminho/para/linux-7.3.6/drivers/gpu/drm/i915 "$B/drivers/gpu/drm/"
sudo cp -a /caminho/para/linux-7.3.6/drivers/platform/x86/intel_ips.h "$B/drivers/platform/x86/"
sudo make -C "$B" M="$M" modules -j"$(nproc)"
sudo ls -lh "$M/i915.ko"
```

Backup, compressão, instalação e regeneração de dependências/initramfs:

```bash
sudo cp -f /lib/modules/$KVER/kernel/drivers/gpu/drm/i915/i915.ko.zst \
          /lib/modules/$KVER/kernel/drivers/gpu/drm/i915/i915.ko.zst.orig
sudo zstd -19 -q -f -o /tmp/i915-new.ko.zst "$M/i915.ko"
sudo install -m 644 /tmp/i915-new.ko.zst \
     /lib/modules/$KVER/kernel/drivers/gpu/drm/i915/i915.ko.zst
sudo depmod -a "$KVER"
sudo mkinitcpio -p linux
```

Remova os fontes copiados da árvore de headers para que builds DKMS posteriores não os peguem:

```bash
sudo rm -rf "$M"
sudo mkdir -p "$M"
sudo cp -a /caminho/para/linux-7.3.6/drivers/gpu/drm/i915/{Kconfig,Kconfig.debug,Kconfig.profile} "$M/"
sudo rm -f "$B/drivers/platform/x86/intel_ips.h"
```

Ou simplesmente rode `sudo ./video/scripts/build-install-i915.sh /caminho/para/linux-7.3.6`, que faz exatamente isso.

### 3. Reconstruir o Mesa

O script automático usa o PKGBUILD oficial do Arch fixado em `26.3.1-3`, adiciona o patch `0008` e roda `makepkg -si`. Se preferir fazer na mão, o caminho testado foi reconstruir apenas a biblioteca Gallium:

```bash
meson setup build -Dprefix=/usr/local -Dbuildtype=release \
      -Dgallium-drivers=iris -Dvulkan-drivers= -Dplatforms=x11,wayland
ninja -C build
sudo cp -a /usr/lib/libgallium-26.3.1-arch1.3.so \
          /usr/lib/libgallium-26.3.1-arch1.3.so.orig
sudo install -m 755 build/src/gallium/libgallium-26.3.1-arch1.3.so \
                /usr/lib/libgallium-26.3.1-arch1.3.so
```

A biblioteca resultante contém a string `LKF GT2`. `pacman -Qkk mesa` reporta `libgallium-*.so` como alterado — isso é esperado.

Não mantenha `books-gpu-id.service` habilitado: com o ID real no Mesa não é preciso fingir `0x4e71`.

### 4. Configuração

Parâmetros do kernel (`/etc/default/grub`), seguidos de `sudo grub-mkconfig -o /boot/grub/grub.cfg`:

```text
GRUB_CMDLINE_LINUX_DEFAULT="loglevel=3 i915.enable_dc=0"
```

A trava `intel_idle.max_cstate=1` agora é **opcional** (`install-video.sh --cstate-seguro`).
Sem ela a CPU usa os C-states C1, C2 e C3 do ACPI e o consumo parado cai cerca de 25%
(medição em `TEST-RESULTS.md`). Use a trava só se a suspensão falhar no seu aparelho;
uma entrada extra no GRUB com ela é um jeito prático de ter um "modo seguro" no menu.

`/etc/modprobe.d/i915-lkf.conf`:

```text
options i915 enable_guc=0 enable_psr=0 enable_fbc=0 enable_dc=0
```

`/etc/udev/rules.d/99-lkf-runtime-pm.rules`:

```text
ACTION=="add", SUBSYSTEM=="pci", KERNEL=="0000:00:02.0", ATTR{power/control}="on"
ACTION=="add", SUBSYSTEM=="pci", KERNEL=="0000:00:12.5", ATTR{power/control}="on"
```

Depois: `sudo udevadm control --reload` e `systemctl reboot`.

Para suspensão por inatividade no GNOME, rode **como usuário normal** (não com sudo):

```bash
gsettings set org.gnome.settings-daemon.plugins.power sleep-inactive-ac-type 'suspend'
gsettings set org.gnome.settings-daemon.plugins.power sleep-inactive-battery-type 'suspend'
```

Arquivos prontos estão em `video/configs/`.

### 5. Verificação

Após o boot e após um ciclo de suspend/resume:

```bash
cat /sys/class/graphics/fb0/name                  # i915drmfb
cat /sys/class/drm/card1-DSI-1/status             # connected
cat /sys/class/backlight/intel_backlight/brightness
cat /sys/module/i915/srcversion
modinfo -F srcversion i915
sudo dmesg | grep -c 'VBT claims'                  # 0
sudo dmesg | grep -c 'I/O error, dev sda'          # 0
journalctl -b -k | grep 'PM: suspend'
sudo ./video/scripts/verify.sh                    # verificação completa
```

### 6. Rollback

Módulo:

```bash
sudo cp /lib/modules/$(uname -r)/kernel/drivers/gpu/drm/i915/i915.ko.zst.orig \
        /lib/modules/$(uname -r)/kernel/drivers/gpu/drm/i915/i915.ko.zst
sudo depmod -a $(uname -r)
sudo mkinitcpio -p linux
```

Mesa:

```bash
sudo cp /usr/lib/libgallium-26.3.1-arch1.3.so.orig \
        /usr/lib/libgallium-26.3.1-arch1.3.so
```

Configurações: os backups ficam em `/etc/default/grub.bak-s2idle` e `/etc/modprobe.d/i915-lkf.conf.bak-s2idle`; remova `/etc/udev/rules.d/99-lkf-runtime-pm.rules` e rode `grub-mkconfig` novamente.

Ou, mais simples:

```bash
sudo ./video/scripts/rollback.sh
systemctl reboot
```

Boot de emergência: no menu do GRUB, `e`, acrescente `module_blacklist=i915` à linha do kernel. A máquina cai para `simpledrm` + renderização por software.
