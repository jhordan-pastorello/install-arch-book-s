# Leitor de digital — CanvasBio CB2100

Driver para o leitor de digital do Galaxy Book S: um **CanvasBio CB2100** ligado ao SPI
(ACPI `\_SB.PCI0.SPI0.SFPS`, HID `CB2100`). O libfprint oficial não tem suporte. O driver
`canvasbio_spi` foi escrito por engenharia reversa do driver do Windows
(`CanvasBioFingerprintDriver.dll` 3.2.32.882, baixado do Microsoft Update Catalog), usando
como referência o protocolo do CB2000 USB, que é da mesma família.

A comparação das digitais usa o **motor do projeto
[kpagnussat/canvasbio-cb2000](https://github.com/kpagnussat/canvasbio-cb2000)**, de Kristofer
Pagnussat (LGPL-2.1-or-later), copiado sem alterações em `src/canvasbio_spi/cb2000_engine*`.
O sensor é pequeno demais para o comparador padrão do libfprint (NBIS): ele achava de 0 a 9
minúcias por imagem e dava nota 0 até para o mesmo dedo. O motor do CB2000 recebe o tamanho da
imagem como parâmetro e funciona com os 112×96 do CB2100.

## Status

| Item | Status | Detalhe |
| --- | --- | --- |
| Comunicação SPI | ✅ Funciona | modo 3 com **CS ativo alto** (o ACPI descreve CS ativo baixo, e assim o sensor não responde) |
| Identificação | ✅ Funciona | chip id `0x34`, imagem 112×96, 8 bits (~50 µm por pixel) |
| Detecção do dedo | ✅ Funciona | linha GPIO 202 (`ISH_GP_13`) sobe com o dedo; reset na linha 80 |
| Captura de imagem | ✅ Funciona | filtro de mediana vertical remove riscos do sensor |
| Cadastro | ✅ Funciona | 15 toques, pelas Configurações do GNOME ou `fprintd-enroll` |
| Verificação | ✅ Funciona | teste: dedo cadastrado aceito 6 de 6; outros dedos recusados 6 de 6 |
| sudo | ✅ Funciona | `install-fingerprint.sh --sudo`; espera o dedo por 10 s e depois pede a senha |
| Desbloqueio da tela | ✅ Funciona | testado na tela de bloqueio do Noctalia (niri), que fala direto com o fprintd |
| Primeira entrada no GDM | ⚠ Só senha | no GNOME 51 o `gdm-fingerprint` só é usado para desbloquear (`_reauthOnly`), porque o chaveiro precisa da senha |
| Recompilação automática | ✅ Funciona | gancho do pacman recompila o libfprint quando o pacote oficial é atualizado |

## Como funciona

O Arch não tem suporte a módulos TOD no libfprint, então o driver vai **dentro** do libfprint:

1. `pkg/cb2100-libfprint.patch` acrescenta `libfprint/drivers/canvasbio_spi/` (cópia em `src/`:
   o driver e o motor de comparação) e corrige um aviso falso do `fpi_spi_transfer_submit_sync`
   do libfprint 1.94.
2. `pkg/rebuild.sh` baixa o PKGBUILD oficial do Arch da versão instalada, aplica o patch,
   compila como `nobody` e instala o pacote como `libfprint <versão>.1`.
3. `pkg/90-libfprint-cb2100.hook`: quando o pacman instala ou atualiza o `libfprint` oficial,
   dispara `book-s-fingerprint-rebuild.service`, que espera o pacman terminar e roda o
   `rebuild.sh`. Se o libfprint instalado já tem o driver, não faz nada.
4. `pkg/60-cb2100-spidev.rules` liga o leitor ao `spidev` no boot, e
   `pkg/book-s-fingerprint.conf` aumenta o buffer do spidev (a imagem tem 10752 bytes).
   É uma regra do udev, não um serviço de boot.
5. `pkg/fprintd-cb2100-gpio.conf` (em `/etc/systemd/system/fprintd.service.d/`) libera o
   `/dev/gpiochip0` para o fprintd, que roda isolado e só tinha acesso a USB, SPI e hidraw.

Se uma atualização do libfprint mudar algo e a compilação falhar, o pacote oficial continua
instalado: a digital para de funcionar até o patch ser ajustado, mas a senha continua entrando
normalmente. O registro fica em `/var/log/book-s-fingerprint-rebuild.log`.

Observação: o `rebuild.sh` usa `makepkg --skippgpcheck` porque o usuário de compilação não tem a
chave do mantenedor do libfprint; o código vem do GitLab oficial do freedesktop por HTTPS.

## Instalação

```bash
sudo ./fingerprint/scripts/install-fingerprint.sh --sudo   # sem --sudo não mexe no PAM
fprintd-enroll            # ou Configurações > Usuários > Login por impressão digital
fprintd-verify
```

O `--sudo` coloca esta linha antes do `include system-auth` em `/etc/pam.d/sudo` (com cópia em
`/etc/pam.d/sudo.bak-fprint`). Se o dedo falhar ou passar de 10 s, a senha continua valendo:

```
auth		sufficient	pam_fprintd.so timeout=10
```

No login do GDM com digital o chaveiro do GNOME ainda pede a senha uma vez; desbloquear a
tela depois funciona só com a digital.

Para remover e voltar ao libfprint oficial:

```bash
sudo ./fingerprint/scripts/uninstall-fingerprint.sh
```

## Protocolo (resumo)

- Leitura de registrador: escreve `a8 reg`, lê os bytes do valor. Escrita: `a9 reg v0 [v1]`.
- Imagem: escreve `a8 06 00`, lê 10752 bytes.
- Init: reset (linha 80 baixa por 20 ms), `4f 80` cru, `a9 4f 80`, confere `b9 = 0x34`, tabela de
  17 registradores do driver do Windows, `a9 09 00 00`, `a9 0c 00`, espera o status `20 = 01 02`.
- Armar a detecção e capturar: as mesmas sequências do CB2000; a exposição de captura é
  `a9 51 08 25` (o valor `a8` do Windows estoura a imagem).

Detalhes em [`docs/RE-NOTES.md`](docs/RE-NOTES.md). As ferramentas em `tools/` (Python, só
`/dev/spidev`) foram usadas nos experimentos: `cb2100.py` (init/imagem), `wait_finger.py`,
`sweep.py` (exposição) e `speedtest.py` (riscos × velocidade do SPI).

Os drivers do Windows e imagens de digitais não estão no repositório.
