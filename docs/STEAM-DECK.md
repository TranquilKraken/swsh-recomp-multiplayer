# Linux e Steam Deck

A versão Linux é um AppImage x86_64 com o mesmo conteúdo do zip do Windows. Foi feita para o Steam Deck, instalada pelo
[Recomp Launcher](https://github.com/elripalda/RecompLauncher). Como jogar está no [README](../README.md#steam-deck).

**Ainda não foi testada num Steam Deck, nem com o jogo real no Linux.** O que foi testado está no fim desta página.

## Compilar

No Ubuntu 22.04 (ou num contêiner `ubuntu:22.04`), para rodar em qualquer sistema com glibc 2.35 ou mais nova:

```bash
sudo tools/setup_linux.sh          # pacotes
make deps-linux                    # SDL 3, FFmpeg (LGPL), shaderc e cabeçalhos do Vulkan, em build/deps-linux
bash tools/fetch_clang_linux.sh    # clang 18 (o do Ubuntu 22.04 é antigo demais), em build/llvm
bash tools/fetch_zig.sh            # o compilador que vai junto, em build/zig
python3 -m venv .venv && .venv/bin/pip install -r tools/requirements.txt
make gen-helper mod-helper         # lasgen e modbuilder
make -j8 appimage                  # build/dist/SwShRecomp-<versão>-linux-x86_64.AppImage
tests/linux/appimage_test.sh build/dist/*.AppImage   # precisa de xvfb e mesa-vulkan-drivers
```

O GitHub faz o mesmo em `.github/workflows/linux.yml`. Ao publicar uma release, ele acrescenta o AppImage a ela. O zip do
Windows continua sendo posto à mão.

## Como o Recomp Launcher usa o AppImage

Ele descompacta o AppImage numa pasta e roda o `AppRun`; nunca o monta. O `recomplauncher.json` na raiz diz o que fazer
(origem: `tools/release/linux/recomplauncher.json`; o do zip do Windows é `tools/release/windows/recomplauncher.json`, que o
`make dist` copia. **Quem montar o zip à mão deve incluí-lo**, na mesma pasta do `SwShRecomp.exe`).

1. **Preparação:** `AppRun --prepare --game=<pasta>`, sem janela. É a mesma preparação da tela inicial (`gamesetup.c`).
   Escreve em stdout `progress <0..1> <texto>`; uma pasta errada dá `wrong-input game <motivo>` e código 1. Com o jogo já
   pronto, responde `progress 1 Already built`. Roda de novo a cada versão, e sem `--game` quando a cópia do jogador não
   existe mais: recompila com o que guardou.
2. **Jogar:** `AppRun --play` vai direto ao jogo.
3. **Dados:** tudo fica na pasta de `RECOMPLAUNCHER_DATA` (`recompdata`). Sem o Recomp Launcher, em
   `~/.local/share/swsh-recomp-multiplayer`. No Windows essa variável é ignorada: as instalações já existentes guardam tudo
   ao lado do `.exe`.

O `larecomp.ini` fica fora da lista de saves de propósito: ele tem o `player_id`, e dois aparelhos com o mesmo não se
distinguem no multiplayer.

## Padrões no Steam Deck

Valem para o que o `larecomp.ini` ainda não disser (`settings.c`, `machine_defaults`): tela cheia, botões de Xbox (o A do
Deck é o de baixo) e sombras na resolução do jogo.

## O que foi testado

- `tests/linux/appimage_test.sh`: com um substituto do jogo (`make_test_game.py`, sem nada do jogo), a preparação, a
  recompilação com o que o AppImage traz, o código recompilado rodando e a tela inicial.
- A preparação num Arch Linux (a base do SteamOS) sem `/usr/include`.
- `tests/runtime/vnet_test.sh` (multiplayer) no Linux.

**Falta:** o jogo real no Linux; o driver da AMD (RADV) e o desempenho no Deck; o tempo da recompilação no Deck; som,
controle e suspensão; o Recomp Launcher em si, que só foi simulado; o zip do Windows pelo Proton.
