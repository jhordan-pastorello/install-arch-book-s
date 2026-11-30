# Vídeo e display nativo no Galaxy Book S (Lakefield)

Pacote completo para fazer o **i915 dirigir o painel DSI interno** no Samsung Galaxy Book S, em vez do caminho antigo com `simpledrm` + render-only. Tudo foi testado no kernel `7.3.6-arch1-1`, Secure Boot desligado, GNOME Wayland e UFS HS-G3/DKMS intacto.

> Este material é a versão instalável da contribuição já publicada na
> [issue](https://github.com/franke7777/galaxy-book-s-linux/issues/1) e no
> [gist original](https://gist.github.com/jhordan-pastorello/2e39783bce1c770310b8ad96823d341b).
> Os patches foram mantidos intactos; o que mudou aqui foram os scripts e a documentação,
> agora em português e prontos para clonar e rodar.

## Resultado no aparelho testado

| Item | Antes | Depois |
| --- | --- | --- |
| Display | `simpledrm`, composição por CPU | `i915drmfb` em `/dev/dri/card1`, painel DSI `connected` |
| Backlight | daemon PWM escrevendo no registrador da GPU | `intel_backlight`, `max_brightness = 6400` |
| Mesa | override de ID via bind mount (`0x4e71`, JSL) | ID real `0x9840`, reportado como `LKF GT2` |
| Desktop | Sway/Pixman | GNOME Wayland 51.1, GLES2 em `card1` |
| Suspend | mascarado / risco de perder UFS | `s2idle` com resume, mesmo boot, 0 erros de I/O no UFS |
| Kernel | `7.3.6-arch1-1` | inalterado |
| UFS | HS-G3/DKMS | inalterado |

## Instalação rápida

Na raiz do repositório:

```bash
git clone https://github.com/jhordan-pastorello/install-arch-book-s.git
cd install-arch-book-s
sudo ./install-all.sh
```

O `install-all.sh` instala primeiro o workaround de tampa/suspensão e depois executa
`video/scripts/install-video.sh`, que:

1. verifica kernel `7.3.6-arch1-1`, headers, Secure Boot e ferramentas;
2. baixa o kernel `v7.3.6` (ou usa `--kernel-src`) e aplica os patches `0001`–`0007`;
3. compila o `i915` **no próprio aparelho**, faz backup e instala o módulo;
4. reconstrói o pacote Mesa `26.3.1-3` com o patch `0008` e instala;
5. instala `i915-lkf.conf`, a regra udev de runtime PM e ajusta o GRUB;
6. roda `depmod`, `mkinitcpio`, `udevadm` e `grub-mkconfig`.

Depois:

```bash
systemctl reboot
sudo ./video/scripts/verify.sh
```

> **Nunca use sysrq para reiniciar este aparelho.** Use apenas `systemctl reboot`.

## Pré-requisitos

- Arch Linux, kernel `7.3.6-arch1-1` com headers instalados.
- Secure Boot desligado.
- `books-ufs` DKMS já funcionando (o script só avisa se não encontrar).
- Pendrive Arch por perto, capaz de montar o eUFS, e backup do `/etc/default/grub`.
- Espaço em disco e tempo: o build do kernel e do Mesa é demorado.

## Árvore deste pacote

```
video/
├── README.md                         este arquivo
├── docs/
│   ├── INSTALL.md                    passo a passo (automático e manual)
│   ├── TEST-RESULTS.md               evidências coletadas no aparelho
│   └── CAMERA-STATUS.md              estado da câmera interna (fora de escopo)
├── patches/
│   ├── 0001 ... 0007                 patches do i915 para v7.3.6
│   ├── 0008-mesa-iris-add-lakefield-9840.patch
│   ├── i915-lakefield-native-display-v7.3.6.patch   patch único (igual a 0001–0007)
│   └── mesa-26.3.1-lakefield-9840.patch             cópia do patch do Mesa
├── configs/
│   ├── i915-lkf.conf                 opções do módulo
│   ├── 99-lkf-runtime-pm.rules       runtime PM desligado em 00:02.0 e 00:12.5
│   ├── grub-snippet.txt              parâmetros do kernel
│   └── gsettings.txt                 suspensão por inatividade no GNOME
└── scripts/
    ├── install-video.sh              instalador completo de vídeo
    ├── build-install-i915.sh         compila/instala só o i915
    ├── build-install-mesa.sh         reconstrói/instala só o Mesa
    ├── verify.sh                     verificação pós-boot/pós-resume
    └── rollback.sh                   desfaz só as mudanças de vídeo
```

## Atenção: caminho alternativo

Este pacote **substitui** o caminho render-only (`books-i915` + `books-gpu-id.service`).
Quando ele está ativo:

- não instale/carregue o `books-i915` render-only;
- não habilite `books-gpu-id.service` nem use `gpu/device-id`;
- `/dev/dri/card1` é a placa i915; `card0` pode não existir;
- mantenha o hook `kms` no initramfs;
- mantenha o runtime PM desligado em `00:02.0` e `00:12.5`.

Nada disso mexe no UFS: o `ufshcd-pci` HS-G3, os pacotes DKMS e o initramfs do UFS permanecem como estão.

## Desfazer

```bash
sudo ./video/scripts/rollback.sh
systemctl reboot
```

Para remover tudo, incluindo o workaround de tampa:

```bash
sudo ./uninstall-all.sh
systemctl reboot
```

## Câmera

A câmera interna está fora de escopo e não funcionava. O diagnóstico completo foi preservado em
[`docs/CAMERA-STATUS.md`](docs/CAMERA-STATUS.md) para quem quiser continuar a pesquisa.

## Licença

Os patches de kernel/Mesa mantêm as licenças upstream (GPL-2.0-only). Os scripts e arquivos de configuração também são GPL-2.0-only. O repositório como um todo é MIT — veja [LICENSE](../LICENSE).
