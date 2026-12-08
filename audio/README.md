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
| Alto-falantes internos | ❌ Não funciona | o amplificador não é ligado (veja abaixo) |
| Microfone embutido (DMIC) | ❌ Não funciona | passa pelo DSP da Intel, que no modo de teste grava só zeros |

## Instalação (fone)

```bash
sudo ./audio/scripts/install-audio.sh
```

Instala dois arquivos e aplica na hora:

- `configs/book-s-audio.conf` (`/etc/modprobe.d/`): `dsp_driver=1` (usa o driver HDA comum, não o
  DSP) e `snd_hda_intel model=144d:c824`, o ajuste "Samsung ELECTRONICS" do ALC298 do kernel.
- `configs/60-book-s-audio.rules` (`/etc/udev/rules.d/`): ensina o ID `8086:98c8` ao
  `snd_hda_intel` com o `driver_data` de Ice Lake.

Se o Firefox ficar mudo depois, feche e abra de novo: ele perde a ligação com o PipeWire quando
o driver de som é trocado.

Desinstalar: `sudo ./audio/scripts/uninstall-audio.sh`.

## O que foi descoberto sobre os alto-falantes e o microfone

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
