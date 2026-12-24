# AdvanceRetro PS4

> Versão do [shadPS4](https://github.com/shadps4-emu/shadPS4) para uso dentro do AdvanceRetro. **Não é o shadPS4 oficial** e não tem ligação com a equipe dele: problemas daqui não devem ser levados a eles. Não inclui jogos nem arquivos da Sony.
>
> *This is an unofficial shadPS4 build with an "integrated mode" for the AdvanceRetro app. It is not affiliated with or supported by the shadPS4 team. No games or Sony files included.*

O PS4 próprio é o shadPS4 com o **modo integrado** do AdvanceRetro: o jogo é desenhado dentro da janela do app, e o app controla o emulador. O canal é local (named pipe no Windows) e pede uma senha de uso único.

A base é o commit do shadPS4 em `BASE` (versão 0.22.0).

## Arquivos

| Arquivo | O que é |
| --- | --- |
| `BASE` | Commit do shadPS4 usado como base |
| `src/AdvanceRetro.h`, `src/AdvanceRetro.cpp` | O modo integrado: canal, comandos e janela dentro do app (a lista dos comandos está no `.h`) |
| `aplicar.py` | Copia os dois arquivos e põe os ganchos no shadPS4. Para com aviso se o shadPS4 mudou |
| `teste/jogo/` | "Teste do PS4": um programa livre, feito aqui, que mostra se imagem, botões, som e gravação funcionam |
| `teste/janela.cjs` | O emulador compilado dentro de uma janela do Electron, no Windows e no Linux |
| `.github/workflows/compilar.yml` | Compila para Windows e Linux (com os passos do próprio shadPS4) e roda o teste |

## O que o app controla com o jogo aberto

Pausar, continuar, sair, captura, posição e tamanho, volume, filtro FSR, nitidez, FPS na tela, seta do mouse, teclas e botões, e os botões de quem joga de longe (o amigo ou o celular, jogadores 1 a 4). O shadPS4 não tem estados salvos nem muda a velocidade do jogo.

## Jogos

Só rodam cópias já abertas, em pasta (com o `eboot.bin`), tiradas do próprio console da pessoa. Nada daqui abre jogo trancado nem baixa jogo.

## Compilar

```sh
git clone --recursive https://github.com/shadps4-emu/shadPS4 && cd shadPS4 && git checkout $(cat ../BASE) && git submodule update --init --recursive
python3 ../aplicar.py .
```

Depois, siga os guias em `documents/` do shadPS4. No GitHub, a compilação roda sozinha a cada mudança e o resultado fica em "Artifacts".

## Licença

O shadPS4 é GPL-2.0 ou posterior (`LICENSE`), e as nossas mudanças também. Quem receber o emulador tem direito ao código. Este código foi escrito com ajuda de IA, e nada daqui é enviado ao shadPS4, que pede a declaração do uso de IA e uma pessoa que responda pelo código.
