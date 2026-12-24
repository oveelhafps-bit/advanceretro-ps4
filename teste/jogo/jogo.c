// SPDX-FileCopyrightText: 2026 AdvanceRetro
// SPDX-License-Identifier: GPL-2.0-or-later
//
// "Teste do PS4": um programa livre para conferir o emulador, sem nada da Sony. A cor da tela conta o que aconteceu:
//   azul: abriu sem save        verde: abriu com save
//   vermelho: X (✕) apertado    amarelo: OPTIONS apertado (também grava o save)
// O quadrado preto é do jogador 2 e só aparece quando ele entra.
// O quadrado branco anda com o direcional ou o analógico esquerdo, e a barra de cima anda sozinha (mostra que não travou).
#include <stdint.h>

typedef struct { uint8_t x, y; } Alavanca;
typedef struct { uint32_t botoes; Alavanca esq, dir; uint8_t resto[256]; } Controle;

int sceKernelAllocateDirectMemory(int64_t, int64_t, uint64_t, uint64_t, int, int64_t *);
int sceKernelMapDirectMemory(void **, uint64_t, int, int, int64_t, uint64_t);
int64_t sceKernelGetDirectMemorySize(void);
int sceKernelCreateEqueue(void **, const char *);
int sceKernelWaitEqueue(void *, void *, int, int *, void *);
int sceKernelOpen(const char *, int, int);
int64_t sceKernelWrite(int, const void *, uint64_t);
int sceKernelClose(int);
int sceKernelUsleep(unsigned);
int scePthreadCreate(void **, const void *, void *(*)(void *), void *, const char *);
int sceVideoOutOpen(int, int, int, const void *);
void sceVideoOutSetBufferAttribute(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
int sceVideoOutRegisterBuffers(int, int, void *const *, int, const void *);
int sceVideoOutSetFlipRate(int, int);
int sceVideoOutAddFlipEvent(void *, int, void *);
int sceVideoOutSubmitFlip(int, int, uint32_t, int64_t);
int sceUserServiceInitialize(void *);
int sceUserServiceGetInitialUser(int *);
int sceUserServiceGetLoginUserIdList(int *);
int scePadInit(void);
int scePadOpen(int, int, int, const void *);
int scePadReadState(int, void *);
int scePadGetHandle(int, int, int);
int sceAudioOutInit(void);
int sceAudioOutOpen(int, int, int, uint32_t, uint32_t, uint32_t);
int sceAudioOutOutput(int, const void *);

#define L 1280
#define A 720
#define SAVE "/data/teste-do-ps4.sav"
enum { OPTIONS = 0x8, CIMA = 0x10, DIREITA = 0x20, BAIXO = 0x40, ESQUERDA = 0x80, X = 0x4000 };

static int16_t onda[256 * 2];
static void *som(void *nada) {
	int h, n = 0;
	(void)nada;
	sceAudioOutInit();
	h = sceAudioOutOpen(0xff, 0, 0, 256, 48000, 1); // saída principal, 16 bits, dois lados
	if (h < 0) return 0;
	for (;;) {
		for (int i = 0; i < 256; i++, n++) onda[i * 2] = onda[i * 2 + 1] = (n / 55) % 2 ? 1500 : -1500; // 436 Hz, baixinho
		sceAudioOutOutput(h, onda);
	}
}

static void bloco(uint32_t *t, int x, int y, int w, int h, uint32_t cor) {
	for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) t[j * L + i] = cor;
}

void principal(void) {
	static uint8_t atributo[64], evento[64];
	void *mem = 0, *telas[2], *fila = 0, *linha = 0;
	int64_t fisica = 0, quadro = 0;
	int video, usuario = 0, pad, pad2 = -1, conta, qx = L / 2, qy = A / 2, zx = 200, zy = 200, atual = 0, f, quem[4];
	const uint64_t tam = 0x400000 * 2;
	uint32_t fundo = 0xff1030f0; // azul (ARGB)

	f = sceKernelOpen(SAVE, 0, 0);
	if (f >= 0) { sceKernelClose(f); fundo = 0xff10c030; } // verde

	video = sceVideoOutOpen(0xff, 0, 0, 0);
	sceKernelCreateEqueue(&fila, "quadros");
	sceVideoOutAddFlipEvent(fila, video, 0);
	sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), tam, 0x200000, 3, &fisica);
	sceKernelMapDirectMemory(&mem, tam, 0x33, 0, fisica, 0x200000);
	telas[0] = mem; telas[1] = (char *)mem + 0x400000;
	sceVideoOutSetBufferAttribute(atributo, 0x80000000, 1, 0, L, A, L);
	sceVideoOutRegisterBuffers(video, 0, telas, 2, atributo);
	sceVideoOutSetFlipRate(video, 0);

	sceUserServiceInitialize(0);
	sceUserServiceGetInitialUser(&usuario);
	scePadInit();
	pad = scePadOpen(usuario, 0, 0, 0);
	scePthreadCreate(&linha, 0, som, 0, "som");

	for (;; quadro++) {
		static Controle c, d;
		uint32_t *t = telas[atual], cor;
		scePadReadState(pad, &c);
		if (c.botoes & OPTIONS && fundo != 0xfff0d010) {
			fundo = 0xfff0d010; // amarelo
			f = sceKernelOpen(SAVE, 0x0001 | 0x0200 | 0x0400, 0666);
			if (f >= 0) { sceKernelWrite(f, "salvo", 5); sceKernelClose(f); }
		}
		cor = c.botoes & X ? 0xffe01020 : fundo;
		if (c.botoes & ESQUERDA || c.esq.x < 60) qx -= 8;
		if (c.botoes & DIREITA || c.esq.x > 196) qx += 8;
		if (c.botoes & CIMA || c.esq.y < 60) qy -= 8;
		if (c.botoes & BAIXO || c.esq.y > 196) qy += 8;
		qx = qx < 40 ? 40 : qx > L - 40 ? L - 40 : qx; qy = qy < 70 ? 70 : qy > A - 40 ? A - 40 : qy;
		bloco(t, 0, 0, L, A, cor);
		if (quadro % 30 == 0 && sceUserServiceGetLoginUserIdList(quem) == 0) {
			if (quem[1] == -1) pad2 = -1;
			else if (pad2 < 0) { pad2 = scePadOpen(quem[1], 0, 0, 0); if (pad2 < 0) pad2 = scePadGetHandle(quem[1], 0, 0); }
		}
		if (pad2 >= 0) {
			scePadReadState(pad2, &d);
			if (d.botoes & ESQUERDA || d.esq.x < 60) zx -= 8;
			if (d.botoes & DIREITA || d.esq.x > 196) zx += 8;
			if (d.botoes & CIMA || d.esq.y < 60) zy -= 8;
			if (d.botoes & BAIXO || d.esq.y > 196) zy += 8;
			zx = zx < 40 ? 40 : zx > L - 40 ? L - 40 : zx; zy = zy < 70 ? 70 : zy > A - 40 ? A - 40 : zy;
			bloco(t, zx - 30, zy - 30, 60, 60, d.botoes & X ? 0xffe01020 : 0xff000000);
		}
		bloco(t, (int)(quadro * 6 % (L - 200)), 8, 200, 16, 0xffffffff);
		bloco(t, qx - 30, qy - 30, 60, 60, 0xffffffff);
		sceVideoOutSubmitFlip(video, atual, 1, quadro);
		sceKernelWaitEqueue(fila, evento, 1, &conta, 0);
		atual ^= 1;
	}
}

__asm__(".globl _start\n_start:\n  xor %ebp,%ebp\n  and $-16,%rsp\n  call principal\n  ud2\n"
	".section .data.sce_process_param,\"aw\"\n.globl _sceProcessParam\n.balign 8\n_sceProcessParam:\n"
	"  .quad 0x50\n  .long 0x4942524f\n  .long 3\n  .long 0x4508101\n  .long 0\n  .fill 6,8,0\n.text\n");
void *__dso_handle = 0;
