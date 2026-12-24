#!/bin/sh
# Monta o "Teste do PS4" (eboot.bin e param.sfo). Precisa de clang, ld.lld, go e python3, e do código livre do OpenOrbis.
# Uso: sh montar.sh <pasta com o OpenOrbis-PS4-Toolchain e o create-fself> <pasta de saída>
set -e
AQUI=$(cd "$(dirname "$0")" && pwd); OO=$1; SAIDA=$2; T=$(mktemp -d); mkdir -p "$T/lib" "$SAIDA/sce_sys"
# bibliotecas vazias só com os nomes das funções: quem as tem de verdade é o console (aqui, o emulador)
faz() { n=$1; shift; for f in "$@"; do printf '.globl %s\n.type %s,@function\n%s: ret\n' $f $f $f; done > "$T/$n.s"; clang --target=x86_64-pc-freebsd12-elf -c "$T/$n.s" -o "$T/$n.o"; ld.lld -m elf_x86_64 -shared -soname $n.so "$T/$n.o" -o "$T/lib/$n.so"; }
faz libkernel sceKernelAllocateDirectMemory sceKernelMapDirectMemory sceKernelGetDirectMemorySize sceKernelCreateEqueue sceKernelWaitEqueue sceKernelOpen sceKernelWrite sceKernelClose sceKernelUsleep scePthreadCreate
faz libSceVideoOut sceVideoOutOpen sceVideoOutSetBufferAttribute sceVideoOutRegisterBuffers sceVideoOutSetFlipRate sceVideoOutAddFlipEvent sceVideoOutSubmitFlip
faz libSceUserService sceUserServiceInitialize sceUserServiceGetInitialUser sceUserServiceGetLoginUserIdList
faz libScePad scePadInit scePadOpen scePadReadState scePadGetHandle
faz libSceAudioOut sceAudioOutInit sceAudioOutOpen sceAudioOutOutput
clang --target=x86_64-pc-freebsd12-elf -O2 -fPIC -ffreestanding -fno-builtin -Wall -c "$AQUI/jogo.c" -o "$T/jogo.o"
ld.lld -m elf_x86_64 -pie --script "$OO/tc/link.x" --eh-frame-hdr -e _start -L"$T/lib" -lkernel -lSceVideoOut -lSceUserService -lScePad -lSceAudioOut "$T/jogo.o" -o "$T/jogo.elf"
(cd "$OO/create-fself/cmd/create-fself" && [ -x "$OO/fself" ] || (cp go-linux.mod go.mod && go build -o "$OO/fself"))
OO_PS4_TOOLCHAIN="$T" "$OO/fself" -in="$T/jogo.elf" -out="$SAIDA/jogo.oelf" -eboot "$SAIDA/eboot.bin" -sdkver 0x4508101
python3 "$AQUI/sfo.py" "$SAIDA/sce_sys/param.sfo"; rm -rf "$T"; ls -l "$SAIDA"
