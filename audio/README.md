# Áudio do Galaxy Book S

Por padrão o Book S fica **sem nenhuma placa de som** no Linux. O controlador de áudio é um
Intel cAVS do Lakefield (`8086:98c8`) com um codec **Realtek ALC298** (SSID `144d:c18b`). O driver
que o kernel escolhe (`snd_soc_avs`, o DSP da Intel) não consegue carregar o firmware, e o
`snd_hda_intel` não conhece o ID do Lakefield.

## Status

| Item | Status | Detalhe |
| --- | --- | --- |
| Fone de ouvido (saída) | ✅ Funciona | `snd_hda_intel` com o ID `8086:98c8` ensinado como Ice Lake; testado depois de reiniciar |
| Microfone do fone | ⚠ Não testado | entrada `Mic` (pino 0x18) do mesmo codec |
| Alto-falantes internos | ✅ Funciona | estéreo, 4 amplificadores; `book-s-alc298.fw` reaplicado em todo boot e quando o áudio volta da economia de energia |
| Microfone embutido (DMIC) | ✅ Funciona no modo DSP | o controle `DMIC Volume` do avs começa em 0 (gravava só zeros); o serviço põe no máximo |

## Dois modos

| Modo | Instalador | Alto-falantes | Fone | Microfone embutido | Precisa |
| --- | --- | --- | --- | --- | --- |
| **DSP (recomendado)** | `install-audio-dsp.sh <firmware>` | ✅ | ✅ | ✅ | firmware do DSP do pacote Intel SST do Windows |
| HDA | `install-audio.sh` | ✅ | ✅ | ❌ | nada |

### Modo DSP (tudo funcionando)

```bash
sudo ./audio/scripts/install-audio-dsp.sh ~/Downloads/dsp_fw_release.bin
sudo reboot
```

- Firmware: `Fw/dsp_fw_release.bin` (10.28.0.7068) do pacote **Intel SST 10.28.0.9174** do catálogo do
  Microsoft Update (`VEN_8086&DEV_98C8`). O firmware do `linux-firmware` é recusado pela ROM do Lakefield.
  Ele não é redistribuível, por isso não está aqui.
- `configs/dsp/book-s-audio.conf`: `snd_intel_dspcfg dsp_driver=4` (driver `snd_soc_avs` do kernel).
- `book-s-audio-init.service` (`configs/dsp/book-s-audio-init`): acha o codec ALC298, manda os mesmos
  verbos do `book-s-alc298.fw` (amplificadores) e os registra em `init_verbs`, que o kernel reaplica
  quando o codec acorda. Também põe `DMIC Volume` no máximo.
- O PipeWire mostra o microfone como `avs_dmic` (2 canais, 48 kHz).

Depois de trocar de modo, **reinicie**: a ROM do DSP só aceita o firmware num boot limpo.

### Modo HDA (sem microfone embutido)

```bash
sudo ./audio/scripts/install-audio.sh
```

Instala três arquivos e aplica na hora:

- `configs/book-s-audio.conf` (`/etc/modprobe.d/`): `dsp_driver=1` (usa o driver HDA comum, não o
  DSP) e `snd_hda_intel model=144d:c824`, o ajuste "Samsung ELECTRONICS" do ALC298 do kernel.
- `configs/book-s-alc298.fw` (`/lib/firmware/`): ajustes de coeficiente do codec copiados do driver do
  Windows e a ligação dos 4 amplificadores dos alto-falantes. O `snd_hda_intel` carrega com
  `patch=book-s-alc298.fw`.
- `configs/60-book-s-audio.rules` (`/etc/udev/rules.d/`): ensina o ID `8086:98c8` ao
  `snd_hda_intel` com o `driver_data` de Ice Lake.

Se o Firefox ficar mudo depois, feche e abra de novo: ele perde a ligação com o PipeWire quando
o driver de som é trocado.

Desinstalar: `sudo ./audio/scripts/uninstall-audio.sh`.

## Como os alto-falantes foram ligados

Os alto-falantes usam **4 amplificadores inteligentes** atrás do codec, acessados pelo "túnel" de
coeficientes do ALC298 (nó `0x20`: `0x22` escolhe o amplificador, `0x23` o registrador, `0x25` o
valor, `0x26 = 0xb011` grava). É a mesma família do ajuste `alc298-samsung-amp-v2` do kernel, mas
com outros endereços e canais:

| Amplificador | Alto-falante | Canal configurado |
| --- | --- | --- |
| `0x39` | direito | direito |
| `0x38` | direito | direito |
| `0x3c` | esquerdo | esquerdo |
| `0x3d` | esquerdo | esquerdo |

O ajuste do kernel usa `0x38` como esquerdo e não toca no `0x3c`/`0x3d` com essa configuração, por
isso só saía som de um lado ou nenhum.

Os dados vieram do **Windows rodando a partir de um pendrive** (instalado numa VM sem acesso ao
hardware, depois copiado para o pendrive e ligado no notebook) com o `RtHDDump` do driver Realtek
Samsung 6.0.9956.1. O dump está em [`docs/windows-dump/RtHDDump-codec.txt`](docs/windows-dump/RtHDDump-codec.txt).
Ele mostrou o amplificador `0x39` com `0x203a`/`0x23ff` e 16 coeficientes do codec diferentes do
Linux (`0x03 0x05 0x08 0x0e 0x0f 0x10 0x29 0x2a 0x2b 0x2d 0x2e 0x32 0x4e 0x50 0x55 0x80`), que
o `book-s-alc298.fw` também aplica. Os amplificadores de cada lado foram achados tocando um tom só
no canal esquerdo ou só no direito e ligando um endereço por vez, a partir de um boot limpo.

Para testar sem reiniciar: `sudo ./audio/scripts/speakers-on.sh`.

## Histórico da investigação


Resumo; os detalhes estão em [`docs/RE-NOTES.md`](docs/RE-NOTES.md).

- **Não é SoundWire.** As entradas `SWD0..7` do ACPI são um modelo genérico da Intel. O codec está no
  link HDA e não há amplificador I2C no ACPI.
- **DSP da Intel:** o firmware do `linux-firmware` (`intel/avs/lkf`, 10.28.0.12823) é recusado pela
  ROM (`status 0x80000012`). O firmware do **pacote Intel SST do Windows** (`Fw/dsp_fw_release.bin`,
  10.28.0.7068, catálogo da Microsoft, VEN_8086&DEV_98C8) é aceito: o DSP sobe e aparecem os
  cartões `HDAudio`, `DMIC` e `PROBE`. Depois de uma falha, ou de usar o `snd_hda_intel`, a ROM
  trava até reiniciar.
- **Pelo caminho do DSP o fone não toca** (o fluxo roda sem erro, mas sai silêncio), e o DMIC grava zeros.
- **Alto-falantes:** o pino do alto-falante (0x17) não produz som com nenhum dos ajustes de amplificador
  do kernel (`alc298-samsung-amp`, `_v2_2_amps`, `_v2_4_amps`), nem ligando os GPIOs do codec, nem
  reproduzindo a rotina de dois amplificadores (`0x31`/`0x34`, comando `0x8010`) achada no driver
  `RTKVHD64.sys` do Windows. A próxima pista é como esse driver liga a flag que escolhe a rotina
  (`0x14049d844`) para o SSID `144dc18b`.

Os drivers do Windows não estão neste repositório (não são redistribuíveis).
