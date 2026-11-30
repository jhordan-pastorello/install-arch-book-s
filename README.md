# Install Arch Book S

Ajudantes para Arch Linux no **Samsung Galaxy Book S** (Intel Lakefield), focados no comportamento de tampa/suspensão.

> **Leia isso primeiro:** nesta máquina a tampa física **não gera nenhum evento visível para o kernel**.
> Fechar a tampa apaga o painel na camada EC/firmware, mas `/proc/acpi/button/lid/LID0/state`,
> dispositivos de input, backlight, DRM e os valores do sensor ISH ficam inalterados. Portanto,
> a suspensão automática ao fechar a tampa fisicamente **não é possível** aqui sem suporte do firmware/EC.
>
> O que este repositório oferece é uma forma confiável de acionar o **mesmo caminho de suspensão por tampa do logind**
> sob demanda via ACPI, além de tudo o que é necessário para sobreviver a suspend/resume e atualizações de kernel.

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
| Vídeo | Painel interno DSI | ✅ Funciona | `card1-DSI-1 = connected` |
| Vídeo | Backlight | ✅ Funciona | `actual_brightness = 1963`, `max = 6400`, `bl_power = 0` |
| Vídeo | i915 | ✅ Funciona | correção publicada na [issue](https://github.com/franke7777/galaxy-book-s-linux/issues/1) e no [gist](https://gist.github.com/jhordan-pastorello/2e39783bce1c770310b8ad96823d341b) |
| Vídeo | Display externo DP/HDMI | ⚠️ Não testado | não houve teste físico nesta sessão |
| Vídeo | Tela apaga ao fechar a tampa | ⚠️ EC/firmware | acontece, mas sem notificação ao Linux |
| Câmera | Câmera interna / webcam | ❌ Não funciona | IPU4/ISH sem caminho funcional; abandonada a pedido |
| Câmera | `CAMERA-STATUS.md` | ✅ Publicado | disponível no mesmo [gist](https://gist.github.com/jhordan-pastorello/2e39783bce1c770310b8ad96823d341b) |
| Entrada | Teclado / touchpad / mouse | ⚠️ Enumerados | presentes como `event9`, `event13`, `event14` |
| Entrada | Botão power | ✅ Funciona | também usado para acordar do s2idle |
| Rede | Wi-Fi `wlp1s0` | ✅ Funciona | SSH e ciclos suspend/resume observados |
| Rede | Bluetooth | ✅ Funciona | pareado e conectado ao celular `realme C71` (`8C:93:8B:67:4A:18`) |
| Sensores | ISH / `hid_sensor_custom` | ⚠️ Carregado, sem evento de tampa | valores estáticos ao abrir/fechar |
| Sensores | Camera lens cover (`event6`) | ⚠️ Sem eventos | switch enumerado, mas não dispara |

## O que está incluído

- Módulo `acpi_call` corrigido e via DKMS para kernels Arch recentes.
- `galaxybook-lidctl` — define o estado da tampa como aberto/fechado.
- Hook do systemd que restaura o estado da tampa para "aberta" após o resume.
- Drop-in do systemd-logind que pede suspensão em eventos de tampa.
- Instalador e desinstalador.

## Ambiente testado

| Item | Valor |
| --- | --- |
| Aparelho | Samsung Galaxy Book S |
| Kernel | `7.3.6-arch1-1` |
| Distribuição | Arch Linux |
| Desktop | GNOME (s2idle) |
| UFS / display | intactos |

## Instalação

```bash
git clone https://github.com/jhordan-pastorello/install-arch-book-s.git
cd install-arch-book-s
sudo ./install.sh
```

O instalador:

1. Verifica se os headers do kernel estão disponíveis (ele **não** atualiza o kernel).
2. Instala/compila o `acpi_call` via DKMS a partir do source incluído e corrigido.
3. Carrega o módulo no boot via `/etc/modules-load.d/acpi_call.conf`.
4. Instala `/usr/local/bin/galaxybook-lidctl`.
5. Instala `/usr/lib/systemd/system-sleep/galaxybook-lid`.
6. Instala `/etc/systemd/logind.conf.d/10-lid.conf` e recarrega o logind.

Nenhuma alteração em UFS, display, i915 ou versão do kernel.

## Uso

```bash
sudo galaxybook-lidctl status
sudo galaxybook-lidctl close   # seta LSTE=0, notifica LID0, logind suspende
sudo galaxybook-lidctl open    # seta LSTE=1, restaura "tampa aberta"
```

Após o resume, o hook devolve automaticamente o estado para `open`, então o próximo `close` funciona de novo.

> A máquina suspende imediatamente após `close`. Acorde com o botão power ou teclado, como de costume.

## Verificação

```bash
cat /proc/acpi/button/lid/LID0/state
journalctl --since '-5 min' --no-pager | grep -iE 'Lid closed|Suspending|suspend entry|suspend exit'
dkms status | grep acpi_call
lsmod | grep acpi_call
```

## Desinstalação

```bash
sudo ./uninstall.sh
```

Remove o módulo, helper, hook, drop-in do logind e a entrada DKMS. Não altera kernel, UFS nem display.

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

## Licença

MIT — veja [LICENSE](LICENSE).
