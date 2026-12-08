# CanvasBio CB2100 (Galaxy Book S) – notas

- ACPI `\_SB.PCI0.SPI0.SFPS`, spi0 (00:1e.2), reset = gpiochip0 linha 80 (ativo baixo), IRQ/dedo = linha 202 (alto = dedo).
- **SPI: modo 3 + CS_HIGH (spidev mode 7), 2 MHz.** Com CS ativo baixo (como diz o ACPI) o sensor não responde (só zeros).
- spidev precisa de `bufsiz=65536` (imagem 10752 B numa mensagem).
- Leitura: `a8 reg` + n bytes → dados a partir do índice 2. Escrita: `a9 reg v0 [v1]`.
- Imagem: `a8 06 00` + 10752 → pixels a partir do índice 3. 112x96, 8 bits, cristas escuras com exposição baixa.
- Chip id (reg b9) = 0x34. Tabela de init do driver Win 3.2.32 em 0x18001f160 (17 triplas, frame `a9 t0 t2 t1`).
- Sequências de armar/capturar: as do CB2000 (ref/libfprint-canvasbio-cb2000/PROTOCOL.md) funcionam.
- Exposição: reg 51 = `<exp> 25`. exp=0x08 → média ~165, boa digital; 0xa8 (valor do Windows p/ detecção) estoura.
- Artefato: traços horizontais curtos de 1 linha; não dependem da velocidade do SPI (0,5–4 MHz). O driver aplica mediana vertical de 3.
- Ferramentas em ../tools: cbspi.py (spidev), cb2100.py (init/power/imagem), wait_finger.py, sweep.py, speedtest.py.
