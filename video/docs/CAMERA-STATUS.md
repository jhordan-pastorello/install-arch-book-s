> **Atualização (2026-12-08):** a câmera passou a funcionar com um driver novo feito por engenharia reversa. Veja [`camera/README.md`](../../camera/README.md). O diagnóstico abaixo ficou como histórico.

# Estado da câmera interna (Galaxy Book S, kernel 7.3.6)

Este arquivo é um acompanhamento da contribuição de i915/display. Ele **não** altera o UFS HS-G3/DKMS nem os patches de display, e o kernel continua `7.3.6-arch1-1`. A câmera está fora de escopo e não funciona; o diagnóstico está preservado aqui para quem quiser continuar.

## Hardware / firmware

- Dispositivo PCI IPU: `8086:9830`, subsistema `144d:c18b`, BAR0 em `0x91000000` (16 MiB).
- CAB da câmera do Windows: `lkf-cam.cab`, SHA1 `c109e8f659dbb1ed5fb097052351bcbeb5046448`.
- Firmware CPD principal instalado como `/lib/firmware/intel/ipu/ipu4p_cpd.bin`:
  `cpd_component_signed.bin`, tamanho `0x17a000`, SHA256 `5182812809336afd3e9e7f1605a38e24b01be13e14960fc3f5eb64f933fd1aae`, versão `0x20200225`.
- Bootloader instalado como `/lib/firmware/intel/ipu/ipu4p_btldr.bin`:
  SHA256 `98d4bf184b38d88dffab0eafb660729cc6795f0e8a7bbc2ddb560ab394820d71`.

## Estado do driver

O driver de referência IPU4P do Dell XPS foi portado para `8086:9830` e compila limpo contra `7.3.6`. O driver de clock `INT346F` foi adaptado com `force_clk_on=1` e chama explicitamente `clk_prepare_enable(int3472->clock.clk)`.

A sequência de power usa a codificação `PWR_STATE` estilo IPU6 (bits `3:4` do ISYS, bits `6:7` do PSYS, `UP_DONE=3`) em vez da FSM legada. O power-on/off de ISYS e PSYS retorna `0`. O override do PSYS é aplicado apenas no power-on, nunca no power-down.

O caminho seguro do Windows lê `SECURITY_CTL raw=0x13e800` e reporta modo seguro, mas nunca produziu o magic `0xb00710ad`. Forçar `secure_mode=false` e carregar o CPD sem autenticação CSE removeu tanto `FW authentication failed` quanto `-ETIMEDOUT`.

Após um reboot limpo, carregar `intel-ipu4p`, `intel-ipu4p-isys` e `int346f` resulta em:

```
/dev/media0
40 x /dev/video*
5 x /dev/v4l-subdev*
```

`media-ctl -p -d /dev/media0` mostra entidades `Intel IPU4P ISYS Capture*` e `Intel IPU4P CSI2 0/1/2`. O módulo `INT346F` registra `INT346F: forced imgclk on (ret 0)`.

## Sensor

- ACPI HID/CID: `HYV1A11`; endereço I2C `0x30`.
- Nó DSDT: `\_SB.PCI0.I2C1.CAMF`, `_DDN "HYV1A1-CRDD"`, `_SUB "MSHW0175"`, `_UID "0"`, `_DEP ICL0`, `_DSM` retorna `"W767"`.
- Rails são ACPI `PXP` (DOVDD/AVDD/DVDD via `IPCS`), então nenhum regulador Linux está ligado ainda.
- Peça do sensor: Hynix Hi-1A1. Arquivos do Windows: `hi1a1.inf`, `hi1a1.sys`, `Hi1A1_W767_LKF.cpf`, `Hi1A1_W767_LKF.aiqb`, `graph_settings_Hi1A1_W767_LKF.xml`.
- Modo alvo do `graph_settings`: `1292x732@30`, RAW10, Bayer `GRBG`, `csi_port="0"`, `pdaf_type="PDAFNone"`, `flip_h=0`, `flip_v=0`.
- `.cpf` e `.aiqb` são containers de tuning; os registradores de inicialização reais estão em `hi1a1.sys`.

### Tabelas de registradores decodificadas de `hi1a1.sys`

Todas as entradas são registros de 16 bytes: `u32 type`, `u32 reg`, `u32 value`, `u32 delay`; terminadas por `type == 0xffffffff`. `type == 2` significa escrita de registrador de 16 bits.

| RVA | Offset no arquivo | Entradas | Finalidade |
| --- | ---: | ---: | --- |
| `0x14001a520` | `0x18b20` | 1 | `0x0b00 = 0x0000` (stream off) |
| `0x14001a540` | `0x18b40` | 1 | `0x0b00 = 0x0100` (stream on) |
| `0x14001a560` | `0x18b60` | 1 | `0x0208 = 0x0102` (antes de CSI/window setup) |
| `0x14001a580` | `0x18b80` | 1 | `0x0208 = 0x0002` (depois de CSI/window setup) |
| `0x14001a5a0` | `0x18ba0` | 161 | tabela de init do sensor |
| `0x14001afc0` | `0x195c0` | 33 | tabela do modo `1292x732` |

O descritor de modo em `.data` contém `width=0x050c` (1292), `height=0x02dc` (732), `fps=30` e `0x169a2200` = `379200000` Hz como frequência de link candidata.

O controle de stream em `hi1a1.sys` (`0x140006ce8`) usa as tabelas de entrada única em `0x14001a520`/`0x14001a540`. As escritas `0x0208` em `0x14000765c`/`0x140007794` enquadram escritas em `0x020e`, `0x020a`, `0x0212` e `0x0214`.

## Trabalho restante

Não existe driver V4L2 subdev público para `HYV1A11`, e o `ipu-bridge.c` do mainline não tem entrada `HYV1A11` em `ipu_supported_sensors`, então nenhum swnode é criado. O grafo de mídia ainda não tem entidade de sensor e nenhuma captura real foi feita com sucesso.

Próximos passos:

1. Adicionar um driver V4L2 subdev out-of-tree mínimo para `HYV1A11` (match ACPI, I2C `0x30`, 2 lanes CSI-2, MCLK 24 MHz, RAW10 GRBG `1292x732@30`, clock via `INT346F`, rails via ACPI `PXP`).
2. Aplicar a tabela de init de 161 entradas, a tabela de modo `1292x732`, as escritas de enquadramento `0x0208` e stream on/off via `0x0b00`.
3. Patchear `ipu-bridge.c` localmente ou replicar a criação de swnode para que o sensor apareça em `/dev/media0`.
4. Configurar links/formatos com `media-ctl`/`v4l2-ctl` no `CSI2 0` e testar captura com `ffmpeg`/`gst-launch-1.0`.

Testes no Samsung exigem reboot limpo entre cargas do IPU; reboot por sysrq é inseguro nesta placa. Use `systemctl reboot` e confirme sempre `enable=0` e nenhum módulo IPU carregado antes de uma nova carga.
