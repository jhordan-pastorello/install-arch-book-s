# Engenharia reversa do iacamera64.sys (Lakefield, W767)

Endereços são do iacamera64.sys do CAB c109e8f6… Regiões de registradores: tabela em 0x1400ebd00 = {0x100000, 0x100000, 0}
(região 0 e 1 = BAR+0x100000, região 2 = buttress em BAR+0).

## Boot do firmware (fcn.140022080)
0x78 = endereço do pkg_dir, 0x80 = tamanho; IPC reset; BOOT_LOAD; espera FWSETUP=1; magic 0xb00710ad em região0+0x188000
(= BAR+0x288000 = PSYS+0x8000); AUTHENTICATE_RUN; FWSETUP=2.

## MMUs (fcn.14004f920, sem trustlet)
ISYS: região1+0xe0000 (info 0x10), +0xe0100 (streams). PSYS: região0+0x128000 (info 0x10), +0x128100, +0x128600.
L1 em +4 (pfn), INFO +8, streams L1 +0xc, L2 +0x4c. Tamanhos de bloco: ver patch-lkf.py. Zera região0+0x124700..0x12470c.

## Syscom (fcn.140051050)
COMMAND em DMEM+8; CONFIG/STATE no buttress FW_BOOT_PARAMS (0x4000/0x4004; conjunto "seguro" 0x400c/0x4010/0x4014 não funcionou no Linux).

## ISYS
- ABI do firmware = IPU6 (ipu6_fw_isys_*): token de proxy respondido.
- Conversão host→firmware da config de stream (fcn.1400523c0) gera exatamente `ipu6_fw_isys_stream_cfg_data_abi`
  (crop 0x00, input_pins[4]×16 em 0x10, output_pins[5]×56 em 0x50, compfmt 0x168, nof_* 0x16c/0x16d,
  send_* 0x16e..0x171, src 0x172, vc 0x173, isl_use 0x174).
- Validação (fcn.140050540): src < 26, vc < 16, ≤4 entradas, ≤5 saídas, stride múltiplo de 64, pt < 11, ft < 30.

## CSI (diferente do IPU4P/Surface!)
- Base do CSI = região1 (ISYS) + 0x60000.
- 4 portas físicas A–D. GPREG por porta em CSI+0x9800/0xb800/0xd800/0xf800 (SRST em +0, HPLL_FREQ +8, ISCLK_RATIO +?, PORT_CONFIG; +0x14 lido/escrito nos 4).
- Origem do firmware → porta: 0–3 → A, 4–7 → B, 8–11 → C, 12–15 → D, 16–19 → A..D.
- Receptores (tabela em fcn.14004bb30, índice = origem): A 0x8b00/0x9300, B 0xab00/0xb300, C 0xcb00/0xd300, D 0xeb00/0xf300 (+CSI base).
  O sensor (origem 12) usa CSI+0xeb00 = ISYS+0x6eb00. O driver do SP7 usa ISYS+0x6c600 para a "porta 7": ERRADO no LKF.
- CCsiRx::Start (0x14004dab0): +4 NOF_ENABLED_LANES, RX_CONFIG=3, (C-PHY) +4 lanes, +0x18 timeout=1000;
  ConfigMipiClk (0x14004d6e0): termen/settle em +0x30/+0x34 (clk) e dados; ConfigCRCDRC/BlockBuilding/BBAFE (0x14004d3d0).
- Status de IRQ do CSI em CSI+0x4208 (0x64208).

## Travamento
O stream com ABI IPU6 + sensor travou a máquina. Suspeita principal: o código CSI/PHY do IPU4P escrevendo em endereços
de receptor/PHY que não existem no Lakefield (0x6c600, GPREG 0x66800/0x6e800, buttress CPHY/DPHY DLL). Próximo passo:
reescrever o caminho CSI do 9830 com o mapa acima, e testar primeiro sem o firmware de stream (só configurar o receptor).

## Marco (2026-12-08 08:53)
Com patch-lkf.py passos 1–7 (sem setup IRQ/PHY do Ice Lake, ISR no-op, polling, ISYS nunca suspende):
- resume do ISYS completo, firmware pronto;
- STREAM_OPEN_DONE (config: entrada 1292x732 dt 0x2b, saída stride 2624 pt 3 ft 24, src 12);
- STREAM_START_AND_CAPTURE_ACK;
- sistema estável. O receptor CSI ainda não é programado (lkf_csi_hw=0), então não chegam frames.
Causas dos travamentos anteriores: (1) desligar o ISYS com o SP rodando; (2) acessos a blocos do Ice Lake
(ISR/IRQ/PHY) e leituras especulativas de registradores da MMU.
Próximo: programar o receptor CSI da porta D como o iacamera64.sys (CCsi::Prepare + CCsiRx::Start), depois ligar o sensor.

## Marco (2026-12-08 09:26): dados do sensor chegam
- Receptor D-PHY (CCsiRx) = CSI + tabela {0x8000,0x8100,0x8200,0x8300, 0xa000.., 0xc000.., 0xe000..0xe300} por origem;
  origem 12 → ISYS+0x6e000 (regs 0x00–0x54 vivos depois do PORT_CONFIG). 0x6eb00 é o "pipe" (outro objeto).
- PORT_CONFIG D = 0x16 (x1x1, codificação do JSL) aceito: GPREG D +0x18 vira 0x8016.
- PHY BB 12 (crc 13, drc 32, AFE 0x44104015) + temporização/config/lanes/enable do IPU4P no 0x6e000:
  o firmware gera FRAME_SOF do CSI2-7 (≈10 kHz, sem EOF) → dados chegam, mas temporização/lanes ainda erradas.

## CSI: o que o host do Windows programa (2026-12-08)
- CCsi::AddInput (0x140047a80): tipo 0 = CCsiSensorPipe (fcn.14004ba60), 1 = PixGen TPG, 2 = PRBS.
  Receptor = CSI + {0x8000..0xe300}[origem]; pipe = CSI + {0x8b00,0x9300,..,0xeb00,0xf300}[origem].
- CCsiSensorPipe+0x20 (CCsiBe, LUTs SP/LP) fica NULL no LKF: o backend é do firmware, o host não programa LUT.
- O "pipe" 0xeb00 é só um controlador de IRQ: edge +0, mask +4, status +8, clear +0xc, enable +0x10, level +0x14;
  bit 16+4*vc = SOF, 17+4*vc = EOF, bits 0..15 = erros DPHY/CSI. Segundo bloco em +0x200 (bit 1 = erro).
  Topo em CSI+0x4200 (máscara por tabelas 0x1400b0d10/0x1400b0d60, "Single bit PH Error corrected"...).
- Então o host só faz GPREG + receptor/PHY + IRQ. Se não chegam dados, o problema é receptor/PHY/sensor ou config do stream.
- Sensor: o bloco MIPI do hi1a1 é 0x0aXX (no hi556 é 0x0bXX). 0x0a10 = 0xa428 vs 0xa828 no hi556 (2 lanes):
  os bits 11:10 parecem o número de lanes (1 vs 2), coerente com o SSDB (1 lane). 0x0b12/0x0b14 = 1292x732.

## Teste lkf_csi_hw=4 (status de IRQ, 758 Mbps, PORT_CONFIG D 0x16)
- pipe D status: 1ª leitura 0x00014008 (bit 16 SOF vc0, bit 14 "Clock lane ULPS", bit 3 "FIFO Full Error"),
  depois só 0x00000008 a cada 150 ms. Sem EOF, sem novos SOF. top 0x4208 = 0, pipe2 = 0.
- Nomes dos bits (strings 0xaf3b0..): 0 PH corrigido, 1 PH múltiplo, 2 CRC, 3 FIFO Full, 4/5 reservado SP/LP,
  6 pacote incompleto, 7 frame sync, 8 line sync, 9 SoT, 10 SoT sync, 11 esc, 12 trigger, 13 ULPS dados,
  14 ULPS clock, 15/16.. inter-frame descartado. (no pipe, bits 16/17 = SOF/EOF.)
- Leitura: o receptor recebe o frame, mas a saída dele não é drenada (FIFO cheio).

## PORT_CONFIG (fcn.140048c30, tabela 0x1400ebb40 {pedido slot0..3, cfg})
- Pedido = lanes por origem (CCsi+0xc4+src*4). Primeira entrada com pedido <= tabela vence.
- Origem 12 (slot 0 da porta D), 1 lane -> {4,0,0,0} -> 0x10. Sem pedido -> 0x1f. Nós usávamos 0x16 ({1,1,0,0}).
- SRST no Prepare só acontece em Prepare repetido (contador +0x104); bit 0x10 para src 0/4/8/12, 0x20 para 1/5/9/13.
- HPLL_FREQ/ISCLK (+8/+0xc) só escritos se CCsi+0xb8/+0xbc != 0 (zerados no construtor).

## Teste PORT_CONFIG D 0x10 (2026-12-08 10:52)
- Igual ao 0x16: 1 SOF, depois só "FIFO Full" (bit 3). Então o PORT_CONFIG não era o problema.
- Novo achado no log: "stream stop time out" e "stream close time out" -> o firmware do ISYS para de responder
  depois que os dados chegam (no teste sem sensor o close respondia). Hipótese: o SP/S2M trava no primeiro
  acesso de DMA do stream (MMU1 "streams" usada pela primeira vez) ou em um bloco sem clock.
- O host do Windows no ISYS só programa: MMU (0xe0000/0xe0100, tabelas iguais às nossas), IRQ do unispart
  (0x7c000..0x7c010, máscara | bit 22 SW), SW IRQ mux 0x7c414/0x7c418 = 0, CSI. 0x7d000 é bloco de trace.
- O grafo do Windows: sensor -> csi_be (stream2mmio, GRBG_10) -> PSYS (isa_lb/isl_ps). ISYS só captura para a memória.
- Passo 18: monitor lê o stat_ctrl do SP (ISYS+0x0..0x1c) para ver run/broken/stalling depois do travamento.

## Teste com monitor do SP (2026-12-08 10:59)
- SPC stat_ctrl = 0x8 (só RUN; sem broken/stall/ready) em todas as 40 amostras; +4 = start PC 0xd16, +0x10 = icache 0x4d800.
  O SP não está travado no barramento; está rodando (provavelmente esperando o fim do frame).
- Tabelas L1/L2 da MMU1 do ISYS conferidas de novo (0x1400eb6e0 tamanhos 1,8,8,8,8,6,6,6,6,1..; L2 2 cada): iguais.
- Próximo: testar o pino MIPI (formato empacotado pgAA -> pt 0, DISCARD_LONG_HEADER) para ver se o
  caminho sem CSI BE SOC drena o FIFO.

## Teste pino MIPI (pgAA, pt 0, ft 0x15, DISCARD_LONG_HEADER) (2026-12-08 11:03)
- Igual: 1 SOF, FIFO Full, stop/close sem resposta. O tipo de pino não importa -> bloqueio antes do backend.
- Windows cria o pino RAW_SOC (pt 3) para o hi1a1 (fcn ~0x1400157f9), como nós.
- IS_FREQ_CTL do Windows: razão (MHz+24)/25 nos bits 7:0 | bit 31 -> 200 MHz = 0x80000008 (o nosso é igual);
  plataformas 3/4: 0x80000006.
- SetISysPower (0x14001e530) também mexe em buttress 0x100c0 (limpa bit 0) e 0x100c8 (bit 26 = 1, 25/27 = 0)
  conforme a plataforma ([0x1400ecac8] 2 ou 3). Passo 19 testa isso no nível lkf_csi_hw=5.

## Teste nível 5 (buttress 0x100c8 bit 26) (2026-12-08 11:09)
- Antes: IS_FREQ 0x80000008, 0x100c0 = 0, 0x100c4 = 0x162d6, 0x100c8 = 0x00180000. Depois: 0x100c8 = 0x04180000.
- Sem mudança: 1 SOF, FIFO Full, firmware não responde ao stop/close.
- Windows: src/vc do stream = CISysStream+0xb8/+0xbc (fcn.1400423a0); isl_use = 2 se algum pino pt 2, 1 se pt 1, senão 0.
  A origem dessa src ainda não foi achada (cópia de config em fcn ~0x140014420, campos +0x26c/+0x278).

## Engenharia reversa "A" (2026-12-08 11:20)
- src: o SSDB do HYV1A11 tem link = 0x0C (12) e lanes = 1 (byte 28/29). O Windows usa o link direto (CISysStream+0xb8 =
  memcpy do argumento de CISysDevice::AddStream). src 12 confirmado.
- Plataforma no Windows (fcn ~0x14012f0ed): 9830 -> [0x1400ecac8] = 3, [0x1400ecacc] = 9 (rev<=1) ou 0xa (rev 2), [0x1400ecad0] = 0.
  QueueISysBufferWhenCsiStable = 0 para nós; EnableCsiErrorBits = 1.
- Ordem no Windows: CCsiSensorPipe::Start = CCsiRx::Start (lanes, RX_CONFIG 3, settle); RX_ENABLE separado (pipe vtbl[4]);
  depois IRQ do pipe (vtbl[7]).
- Conversão da config de stream (fcn.1400523c0) campo a campo: igual à ABI IPU6.
- ACHADO: pino de saída criado (fcn.14002f020) com snoopable = 0 e sensor_type de fcn.140039510 (numeração IPU6SE):
  categoria 0 -> 1..6 (dados VC1, não-snoop, caminho do PSYS); 1 -> 10..17 (VC0, snoop para CPU); 2 -> 7..8 PDAF; 3 -> 9 metadata.
  Nós mandávamos sensor_type 14/15 (numeração IPU6) com snoopable = 1 -> possível caminho de DMA inexistente no LKF.
  Passo 20: sensor_type 1..6 e snoopable 0 no 9830.

## Teste sensor_type 2 / snoop 0 (2026-12-08 11:20) -> sem mudança (1 SOF, FIFO Full, stop/close sem resposta).
## Passo 21: IWAKE
- O driver Linux (ipu6_isys_update_watermark_setting, chamado no stream on do CSI2) liga o IWAKE do ISYS por
  tokens de proxy (GDA_ENABLE_IWAKE, IWAKE_THRESHOLD) e mexe no FABRIC_CONTROL (LTR/DID).
- O iacamera64.sys não tem nada de IWAKE/GDA/watermark. Hipótese: com IWAKE ligado, o ISYS segura os dados no buffer
  de pixels esperando um "wake" da memória que não vem no LKF -> buffer cheio -> FIFO Full no receptor.
- Passo 21: no 9830, pular watermark/IWAKE e set_iwake_ltrdid (mostra o FABRIC_CONTROL no log).

## Teste sem IWAKE (2026-12-08 11:28) -> sem mudança. FABRIC_CONTROL = 0x0bff17ff (LTR 1023/5, DID 1023/2, padrão "desligado").
## Passos 22/23: ordem como o Windows
- O nosso SRST da porta D e o PORT_CONFIG aconteciam DEPOIS do stream start do firmware (no phy on).
  O Windows faz PORT_CONFIG no CCsi::Prepare (antes) e não faz SRST no primeiro Prepare.
- Passo 22: SRST só com lkf_srst=1 (padrão 0). Passo 23: PORT_CONFIG antes do stream open (lkf_early_portcfg=1).

## MARCO (2026-12-08 11:31): FRAMES COMPLETOS!
- Com PORT_CONFIG antes do stream open (passo 23) e sem SRST depois do start (passo 22):
  pipe status 0x00030000 (SOF + EOF) a cada leitura, sem FIFO Full; respostas: FRAME_SOF 4, FRAME_EOF 4,
  PIN_DATA_READY 4, CAPTURE_DONE 3, START_AND_CAPTURE_DONE 1; stop/close sem time out. ~42 ms entre frames.
- Causa do travamento: o SRST/PORT_CONFIG da porta D depois do stream start do firmware desfazia o caminho
  receptor->backend que o firmware tinha montado.
- Falta: o firmware do LKF manda PIN_DATA_READY com buf_id = 0 ("Invalid buf ID") e o driver descartava o frame.
  Passo 24: achar a mensagem pelo endereço do pino (resp->pin.addr) e entregar o buffer ao vb2.

## PRIMEIRA IMAGEM (2026-12-08 11:42)
- Passo 24 resolveu: 5 frames entregues ao v4l2-ctl (/tmp/hi1a1.raw = 5 x 2624 x 732 bytes), 9 SOF/EOF/PIN_DATA_READY.
- Formato: SGRBG10 em 16 bits LE (BA10), 1292x732, stride 2624. Ordem Bayer GRBG confirmada visualmente.
  Valores 82..1023 (black level ~64). Gray-world: ganho R 2.34, B 1.70.
- tools-raw2ppm.py converte um frame para PPM (meia resolução). Imagens em logs/ (fora do git).

## Vários streams no mesmo boot (2026-12-08 12:00)
- Pânico no 2º stream: oops em ipu6_put_fw_msg_buf (msg = 0x80e2b000) no worker de polling. O firmware do LKF
  devolve no PIN_DATA_READY só os 32 bits baixos do buf_id (ou 0). Passo 26: no 9830 nunca usar buf_id
  (casar a mensagem pelo endereço do pino).
- Com isso: stream 1 e 2 entregam frames (9 e 11). Mas o 2º teve "stream stop time out" (sem FLUSH_ACK) e o 3º
  falhou com "stream open error: 3" (stream 0 continua aberto no firmware).
- Passo 25: phy off para o receptor (RX_ENABLE = 0) e desarma o IRQ do pipe.
- Passo 27: parar o sensor antes do flush do firmware (+120 ms), depois flush, CSI off, close.
- safety-on.sh agora não entra em pânico em oops/softlockup (só hardlockup), para o oops aparecer no journal.

## Stop do stream (2026-12-08 12:10–12:22)
- STOP (passo 28, como o Windows): 1º stream fecha limpo (STOP_ACK, SKIPPED nas capturas pendentes), mas no 2º stream
  o MMIO inteiro do ISYS vira 0xffffffff ~36 ms depois do start (antes do sensor ligar). PCI continua ok.
- STOP + FLUSH (passo 29): mesmo resultado. Passo 30: volta a só FLUSH (com ele o 2º stream já tinha funcionado).
- Passo 31: handle de stream rotativo no LKF (um stream preso no firmware não bloqueia o próximo open) e FLUSH repetido
  se o primeiro não tiver ack.
- libcamera 0.7.2 (Arch, com DebayerEGL) reconhece o pipeline intel-ipu6; precisava de EXPOSURE/ANALOGUE_GAIN no sensor.
  hi1a1 = mapa do Hi-847: FLL 0x020e, LLP 0x0206, exposição 0x020a, ganho analógico 0x0212, MWB 0x0214..0x021a, mirror 0x0202.

## Handle rotativo + SRST antes do open (2026-12-08 12:29–12:35)
- 1º stream sempre limpo (status do pipe só SOF/EOF). Do 2º em diante a 1ª leitura do pipe tem "Frame Sync Error"
  (bit 7) no começo; no 2º isso vira FIFO Full e o flush não responde; depois o firmware não captura mais.
- O 3º stream mostra o mesmo erro no início mas sem FIFO Full (firmware já não estava capturando) -> o erro vem
  do início do sensor no 2º power-on (o 1º stream é o 1º power-on do sensor; o probe não liga o sensor).
- SRST antes do open (passo 32) e handle rotativo (passo 31) não resolvem.
- Teste seguinte: hi1a1 keep_on=1 (sensor continua ligado entre streams) para separar "sensor religado" de "ISYS".

## MARCO (2026-12-08 13:06): vários streams por boot
- Passo 33 resolveu: esperar as capturas pendentes terminarem (sensor ainda ligado) antes do FLUSH.
  O firmware do LKF não cancela capturas pendentes no FLUSH: com captura pendente ele trava (FIFO Full, sem ack).
- 4 streams seguidos: todos com 5 frames, FLUSH_ACK e CLOSE_ACK, sem time out (espera de ~160 ms).
- keep_on do hi1a1 não fazia diferença (o religamento do sensor não era a causa).

## MARCO (2026-12-08 13:20): estável e no libcamera
- Passo 34: 20/20 streams seguidos sem erro (pendentes -> sensor standby -> 120 ms -> FLUSH -> CSI off -> close).
- libcamera 0.7.2: "Internal front camera", 1284x732 ou 1280x720, 24 fps, debayer na GPU (Mesa, LKF GT2),
  4,6 ms/frame; CPU do processo cam: 0,44 s user + 0,14 s sys em 10 s de stream (~6% de um núcleo).
- Passo 35: modo normal por padrão (lkf_stop=0, lkf_csi_hw=3, sem msleep de teste, dumps em dev_dbg). lkf_slow=1 volta as pausas.
- cam-load.sh: carrega tudo depois do boot (manual).

## Autostart de um boot + PipeWire (2026-12-08 13:30–13:45)
- book-s-camera-once.service: carregou tudo no boot (rc=0), se desativou. Nenhum erro do IPU no dmesg.
- hi1a1 vinha com trace=1 (STEP + msleep 600): ~6 s para abrir. Agora trace=0 por padrão: ~0,6 s.
- Passo 36: monitor de registradores só com lkf_csi_hw>=4.
- pipewire-libcamera: nó "Câmera frontal interna" (Video/Source). wireplumber-50-book-s-camera.conf desativa os
  nós V4L2 crus do ISYS (pci-0000:00:05.0), senão aparecem ~18 "ipu4p" falsos. gst pipewiresrc captura ok.
- Artefato: uma linha horizontal tracejada branca perto da linha ~624 (de 732). Investigar (pixels defeituosos/linha do sensor).

## Limpeza (branch "limpeza", 2026-12-08 14:20)
- Código do Lakefield isolado em ipu/ipu6-isys-lkf.[ch]: base do receptor por origem, PORT_CONFIG antes do open
  (com SRST só em Prepare repetido), PHY BB 12 (CRC 13, DRC 32, AFE 0x44104015), temporização (379 MHz),
  RX_CONFIG/lanes/enable, stop (RX_ENABLE 0), espera das capturas pendentes.
- Removidos: lkf_stop, lkf_csi_hw/níveis, monitor de registradores, contadores de resposta, dumps, STEP/msleep,
  lkf_probe_fw, lkf_portcfg_d, lkf_srst, lkf_mbps, lkf_slow. O módulo ISYS não tem mais parâmetros.
- patch-lkf.py vira histórico.
- hi1a1: modo 4:3 976x732 (recorte central via 0x0f04 + largura 0x0b12), além do 1292x732.

## Teste do driver limpo (2026-12-08 14:20)
- Boot automático carregou o driver limpo (rc=0). O WirePlumber precisa ser reiniciado depois do carregamento
  (subiu antes da câmera); autostart.sh faz isso agora.
- 20/20 ciclos de captura pelo libcamera, sem erro no dmesg.
- 640x480: o libcamera escolheu sozinho o modo 976x732 do sensor (recorte 4:3), proporção correta.
- Branch "limpeza" mesclado no master.
