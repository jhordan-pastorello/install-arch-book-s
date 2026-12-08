# Leitor de digital — CanvasBio CB2100

Driver para o leitor de digital do Galaxy Book S: um **CanvasBio CB2100** ligado ao SPI
(ACPI `\_SB.PCI0.SPI0.SFPS`, HID `CB2100`). O libfprint oficial não tem suporte. O driver
`canvasbio_spi` foi escrito por engenharia reversa do driver do Windows
(`CanvasBioFingerprintDriver.dll` 3.2.32.882, baixado do Microsoft Update Catalog), usando
como referência o protocolo do CB2000 USB, que é da mesma família.

## Status

| Item | Status | Detalhe |
| --- | --- | --- |
| Comunicação SPI | ✅ Funciona | modo 3 com **CS ativo alto** (o ACPI descreve CS ativo baixo, e assim o sensor não responde) |
| Identificação | ✅ Funciona | chip id `0x34`, imagem 112×96, 8 bits (~50 µm por pixel) |
| Detecção do dedo | ✅ Funciona | linha GPIO 202 (`ISH_GP_13`) sobe com o dedo; reset na linha 80 |
| Captura de imagem | ✅ Funciona | `img-capture` do libfprint gera a digital; filtro de mediana vertical remove riscos do sensor |
| fprintd enxerga o leitor | ✅ Funciona | `fprintd-list` mostra "CanvasBio CB2100 Fingerprint Sensor" |
| Cadastro / verificação | ⚠ Em teste | 15 toques no cadastro, comparação NBIS (bozorth3, limiar 24) |
| Login GDM / tela de bloqueio | ⚠ Em teste | o GDM já tem o perfil PAM `gdm-fingerprint`; ativa sozinho com um dedo cadastrado |
| sudo | ⚠ Opcional | precisa de uma linha no PAM (abaixo) |
| Recompilação automática | ✅ Funciona | gancho do pacman recompila o libfprint quando o pacote oficial é atualizado |

## Como funciona

O Arch não tem suporte a módulos TOD no libfprint, então o driver vai **dentro** do libfprint:

1. `pkg/cb2100-libfprint.patch` acrescenta `libfprint/drivers/canvasbio_spi.c` (cópia em `src/`)
   e corrige um aviso falso do `fpi_spi_transfer_submit_sync` do libfprint 1.94.
2. `pkg/rebuild.sh` baixa o PKGBUILD oficial do Arch da versão instalada, aplica o patch,
   compila como `nobody` e instala o pacote como `libfprint <versão>.1`.
3. `pkg/90-libfprint-cb2100.hook`: quando o pacman instala ou atualiza o `libfprint` oficial,
   dispara `book-s-fingerprint-rebuild.service`, que espera o pacman terminar e roda o
   `rebuild.sh`. Se o libfprint instalado já tem o driver, não faz nada.
4. `pkg/60-cb2100-spidev.rules` liga o leitor ao `spidev` no boot, e
   `pkg/book-s-fingerprint.conf` aumenta o buffer do spidev (a imagem tem 10752 bytes).
   É uma regra do udev, não um serviço de boot.

Se uma atualização do libfprint mudar algo e a compilação falhar, o pacote oficial continua
instalado: a digital para de funcionar até o patch ser ajustado, mas a senha continua entrando
normalmente. O registro fica em `/var/log/book-s-fingerprint-rebuild.log`.

Observação: o `rebuild.sh` usa `makepkg --skippgpcheck` porque o usuário de compilação não tem a
chave do mantenedor do libfprint; o código vem do GitLab oficial do freedesktop por HTTPS.

## Instalação

```bash
sudo ./fingerprint/scripts/install-fingerprint.sh
fprintd-enroll            # 15 toques; mude um pouco a posição do dedo a cada toque
fprintd-verify
```

Digital no `sudo` (opcional). Coloque esta linha **antes** do `include system-auth` em
`/etc/pam.d/sudo`. Se o dedo falhar ou demorar, a senha continua valendo:

```
auth		sufficient	pam_fprintd.so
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
