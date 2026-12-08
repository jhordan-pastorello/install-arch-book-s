# Áudio do Galaxy Book S (Lakefield) – notas

## Estado
- Fone de ouvido: OK com o driver HDA comum (snd_hda_intel + new_id 8086:98c8 como ICL, driver_data 0x46202403,
  dsp_driver=1, model=144d:c824). Arquivos: /etc/modprobe.d/book-s-audio.conf, /etc/udev/rules.d/60-book-s-audio.rules.
- Alto-falantes: mudos. Microfone embutido (DMIC): precisa do DSP.

## Hardware
- Controlador 8086:98c8 (cAVS do LKF), codec Realtek ALC298 no link HDA, SSID 144d:c18b.
- Pinos: 0x17 alto-falante interno (0x90170110), 0x21 fone, 0x18 mic do fone. DMIC no PDM do DSP.
- As entradas SoundWire (SWD0..7) do ACPI são modelo genérico da Intel; não há codec SoundWire.
- Não há amplificador I2C no ACPI.
- NHLT: SSP5 = BT; SSP3 = I2S render 2ch/48k/32-24 (devtype codec); SSP0 = I2S render+capture; PDM 2ch/48k/16.

## DSP (snd_soc_avs)
- Firmware do linux-firmware (intel/avs/lkf, 10.28.0.12823): o ROM recusa (status 0x80000012, lec 0x2c = validação CSE).
- Firmware do Windows (pacote Intel SST 10.28.0.9174, Fw/dsp_fw_release.bin, 10.28.0.7068) em
  /lib/firmware/updates/intel/avs/lkf/dsp_basefw.bin: o DSP sobe (cartões HDAudio, DMIC, PROBE).
- Depois de uma falha, ou depois de usar o snd_hda_intel, o ROM trava no estado 3 até reiniciar.
- No modo AVS o fone NÃO toca (fluxo roda, codec certo, sem som). O DMIC grava zeros.
- Topologias i2s-test (avs-topology-xml + avstplg) para SSP0/SSP3 em /lib/firmware/updates/intel/avs/; bipes não saem.
- Módulo avs fora da árvore com depuração: ksrc/sound/soc/intel/avs (fontes v7.3.6).

## Amplificador (driver Realtek RTKVHD64.sys, pacote 6.0.9956.1 com HDXSSTSamsung.inf)
- O INF lista SUBSYS_144DC18B, sem ajustes de amplificador.
- RTAIODAT.DAT: índice por SSID; C18B -> blob 'SS_C18B' (tipo 5, efeitos EDS), campo X=0x1d47 igual a C18A/C1AC.
- Ponte I2C do ALC298 pelo widget 0x20: coef 0x22=endereço, 0x23=registrador, 0x25=valor, 0x26=comando
  (0xb011 escrita 16 bits no Linux V2; 0x8010 escrita 8 bits; 0xb012 visto com o endereço 0x10).
- Rotina 0x14048fe78: inicializa amplificadores 0x31 e 0x34 (35 regs 0x0b..0x3a, comando 0x8010); só é chamada
  se a flag [obj+0x47c] estiver ligada (0x14049d844). As flags vêm das configurações por modelo.
- Tabelas V2 (Book2/3) em 0x23ba80…; amp 0x10 em 0x140592290 (reg 0x3a = 0x1dfe/0x0dfe, cmd 0xb012).
- Testado sem sucesso: fixups V1 (c18a), V2_2 (c1ac), V2_4 (c886), GPIOs do codec, init 0x31/0x34,
  bipes em SSP0/SSP3, tudo junto no modo AVS.
- Próximo passo: descobrir como o driver liga a flag 0x47c e escolhe o amplificador para o C18B
  (função 0x140599574 com id 0x17, leitura das configurações), ou achar o comando de leitura da ponte
  para perguntar ao amplificador qual ele é.
