// SPDX-FileCopyrightText: 2026 AdvanceRetro
// SPDX-License-Identifier: GPL-2.0-or-later

// AdvanceRetro: modo integrado do PS4. O jogo é desenhado dentro da janela do AdvanceRetro (janela filha) e o app controla
// o emulador por um canal local (named pipe no Windows, socket Unix nos outros sistemas). É o mesmo canal do PS2 e do PS3.
//
// Linha de comando:
//   --ar-ipc <endereço>   endereço do canal criado pelo app (obrigatório para o modo integrado)
//   --ar-parent <número>  janela do app onde o jogo é desenhado (opcional; sem ele o shadPS4 usa a própria janela)
// A senha de uso único vem na variável de ambiente AR_IPC_TOKEN (nunca na linha de comando).
//
// Protocolo (linhas UTF-8, no máximo 4 KB):
//   app → emulador: pause | resume | stop | show | hide | ping | screenshot | bounds X Y W H
//                   | set volume 0..100 | set upscaler 0|1 (normal, FSR) | set sharpen 0..100 | set show_fps 0|1
//                   | set cursor 0|1 (seta do mouse) | pads (lê de novo as teclas e os botões escolhidos)
//                   | input JOGADOR BOTOES LX LY RX RY (quem joga de longe: 16 botões num número, alavancas 0..255 com o
//                   centro em 128; sem resposta) | input JOGADOR off (saiu)
//   emulador → app: JSON por linha: hello, state (com o código do jogo), perf, progress (abrindo o jogo), escape,
//                   key (F1 a F12), restart (o jogo pediu para abrir de novo), ack, error, bye

#pragma once

#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;
union SDL_Event;

namespace AdvanceRetro {

// Tira da linha de comando o que é nosso, antes de o shadPS4 ler o resto, e conecta ao app
void Start(int& argc, char** argv);

// O app pediu o modo integrado (veio --ar-ipc)?
bool IsActive();

// O jogo deve ser desenhado dentro da janela do app (veio --ar-parent)?
bool IsEmbedded();

// A janela do jogo foi criada: vira filha da janela do app e segue os comandos de posição
void AttachWindow(SDL_Window* window);

// Um quadro do jogo foi mostrado (chamado pela thread de vídeo)
void CountFrame();

// Evento da janela do jogo, na thread principal. Devolve true se o modo integrado tratou
bool HandleEvent(const SDL_Event& event);

// O emulador parou por um erro. No modo integrado avisa o app e fecha o programa; fora dele, volta e não faz nada
void ReportCrash(std::string_view message);

// O jogo pediu para abrir de novo com outros argumentos. No modo integrado quem abre é o app: avisa e fecha
void Relaunch(const std::vector<std::string>& args);

} // namespace AdvanceRetro
