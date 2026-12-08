# Câmera frontal do Galaxy Book S no Linux

Câmera interna do **Samsung Galaxy Book S** (Intel Lakefield) funcionando no Arch Linux: IPU `8086:9830`
+ sensor **Hynix Hi-1A1** (`HYV1A11`), com imagem colorida em apps comuns (Firefox, Meet, OBS) via
**libcamera + PipeWire** e debayer na **GPU**.

Não existia driver Linux para este IPU. O suporte foi feito por engenharia reversa do driver de câmera do
Windows (`iacamera64.sys`, `hi1a1.sys`) sobre o driver IPU4P RFC v2 (do projeto
[sp7-camera-dkms](https://github.com/RWS-HeNa93/sp7-camera-dkms)) e o `intel-ipu6` do kernel.
As notas completas estão em [`docs/RE-NOTES.md`](docs/RE-NOTES.md).

## Status

| Item | Status | Detalhe |
| --- | --- | --- |
| Firmware do IPU (CSE) | ✅ | autentica com o firmware do Windows |
| ISYS (captura) | ✅ | ABI de firmware IPU6, respostas por polling |
| Sensor Hi-1A1 | ✅ | 1292x732 (16:9) e 976x732 (4:3, recorte central), ~24 fps, RAW10 GRBG |
| Abrir/fechar várias vezes | ✅ | 20/20 ciclos seguidos no mesmo boot |
| libcamera / PipeWire | ✅ | "Câmera frontal interna"; exposição e balanço de branco automáticos |
| Firefox / Meet | ✅ | com `media.webrtc.camera.allow-pipewire = true` |
| Uso de CPU da câmera | ✅ | ~6% de um núcleo (debayer na GPU, Mesa `LKF GT2`) |
| Codificação de vídeo pela GPU | ❌ | o `intel-media-driver` não suporta o Lakefield (`8086:9840`); o Meet codifica na CPU |
| Câmera traseira / IR | — | o aparelho não tem |
| Desligar o ISYS | ❌ | não é possível com o firmware rodando: os módulos ficam carregados até o reboot |

## Instalação

Pré-requisitos:

- kernel `7.3.6-arch1-1` (é o único testado);
- o firmware do IPU, que **não** pode ser redistribuído aqui (veja abaixo).

Para o kernel `7.3.6-arch1-1` o repositório traz os módulos **prontos** em `prebuilt/7.3.6-arch1-1/`
(com `SHA256SUMS`), e o instalador usa esses sem precisar compilar. Em outro kernel, ou com `--build`,
ele compila a partir de `src/` (precisa de `linux-headers`).

```bash
sudo ./camera/scripts/install-camera.sh
sudo /opt/book-s-camera/scripts/cam-load.sh   # liga agora, sem reiniciar
cam -l                                         # deve listar "Internal front camera"
```

O instalador usa os módulos prontos (ou compila para o kernel atual), instala tudo em `/opt/book-s-camera`, instala o
ajuste de imagem do libcamera e a regra do WirePlumber, e ativa o serviço `book-s-camera.service`, que
liga a câmera **depois** do desktop. Se um boot travar no meio do carregamento, os boots seguintes pulam
a câmera até você apagar `/var/lib/book-s-camera/trying`. Use `--no-autostart` para não ativar o serviço.

Firefox: em `about:config`, ponha `media.webrtc.camera.allow-pipewire` como `true`. Opcional:
`media.navigator.video.default_width = 1280` e `media.navigator.video.default_height = 720`
(sem isso o Firefox pede 640x480 e o libcamera usa o modo 4:3).

Remover: `sudo ./camera/scripts/uninstall-camera.sh` (`--packages` remove também o libcamera).

### Firmware

Copie o `cpd_component_signed.bin` do driver de câmera do Windows para
`/usr/lib/firmware/intel/ipu/ipu4p_fw.bin`:

- de uma instalação do Windows no próprio notebook:
  `C:\Windows\System32\DriverStore\FileRepository\iacamera64.inf_*\cpd_component_signed.bin`;
- ou do pacote **"Intel Corporation - System - 50.18362.4.1914"** do Microsoft Update Catalog
  (SHA1 do CAB `c109e8f659dbb1ed5fb097052351bcbeb5046448`).

```bash
sudo install -Dm644 cpd_component_signed.bin /usr/lib/firmware/intel/ipu/ipu4p_fw.bin
```

## O que tem aqui

```
camera/
├── README.md
├── docs/RE-NOTES.md      notas da engenharia reversa e dos testes
├── src/
│   ├── ipu/              intel-ipu6 + intel-ipu6-isys com o Lakefield (ipu6-isys-lkf.[ch])
│   ├── hi1a1/            driver do sensor Hi-1A1
│   ├── int346f/          int3472-discrete com o HID INT346F (clock, reset, LED)
│   └── bridge/           ipu-bridge com o sensor HYV1A11
├── prebuilt/7.3.6-arch1-1/  módulos prontos (.ko) + SHA256SUMS
├── configs/              hi1a1.yaml (libcamera), regra do WirePlumber, serviço systemd
├── scripts/              install-camera, cam-load, autostart, uninstall-camera
└── tools/raw2ppm.py      converte um frame RAW10 em imagem (depuração)
```

## Licença

O código em `src/` é GPL-2.0 (como o kernel; veja os cabeçalhos SPDX). Scripts e configurações seguem a licença MIT do repositório.

## Peculiaridades do Lakefield (resumo)

- O bloco CSI fica em ISYS + `0x60000`, com o layout do driver do Windows; o sensor está na porta D,
  origem de firmware 12, 1 lane.
- O `CSI2_PORT_CONFIG` tem que ser escrito **antes** do firmware abrir o stream; resetar a porta depois do
  start quebra o caminho receptor → backend (FIFO cheio, sem fim de frame).
- O firmware devolve `buf_id` truncado (32 bits ou zero) no `PIN_DATA_READY`: o buffer é achado pelo endereço.
- `STREAM_STOP` deixa o firmware num estado que mata o ISYS no próximo start; usa-se `STREAM_FLUSH`, mas só
  depois de todas as capturas pendentes terminarem e do sensor parar no fim de um frame.
- Não há interrupção do IPU: as respostas do firmware são lidas por polling.
- O ISYS não pode ser desligado com o firmware rodando (trava o barramento).

## Limitações conhecidas

- Imagem sem calibração de cor de fábrica (o libcamera usa um ajuste simples: nível de preto 64 e um leve
  reforço de azul). Em cenas muito claras a exposição automática leva 1–2 s para estabilizar.
- Sem codificação de vídeo por hardware: chamadas em 720p pesam na CPU. No Meet, 360p alivia bastante.
- Testado só neste aparelho (`NP767XCM`, BIOS `P07AJD`) e no kernel `7.3.6-arch1-1`.
