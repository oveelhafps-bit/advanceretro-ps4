#!/usr/bin/env python3
"""Coloca o modo integrado do AdvanceRetro no shadPS4. Uso: python3 aplicar.py <pasta do shadPS4>

Copia src/AdvanceRetro.{h,cpp} e põe os ganchos. Cada gancho precisa achar o trecho exato uma vez só: se o shadPS4 mudou,
para com aviso em vez de aplicar pela metade. Rodar de novo na mesma pasta só atualiza os dois arquivos.
"""
import os
import sys

AQUI = os.path.dirname(os.path.abspath(__file__))
INC = '#include "AdvanceRetro.h"\n'

# arquivo, trecho original, trecho novo
GANCHOS = [
    # linha de comando: tira os nossos argumentos antes de o shadPS4 ler os dele, e conecta ao app
    ('src/main.cpp', '#include "common/arch.h"\n', INC + '#include "common/arch.h"\n'),
    ('src/main.cpp', '    CLI::App app{"shadPS4 Emulator CLI"};\n', '    AdvanceRetro::Start(argc, argv);\n\n    CLI::App app{"shadPS4 Emulator CLI"};\n'),
    # janela do jogo: nasce escondida e sem moldura, e vira filha da janela do app
    ('src/sdl_window.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/sdl_window.cpp', '    window = SDL_CreateWindowWithProperties(props);\n',
     '    if (AdvanceRetro::IsEmbedded()) {\n'
     '        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);\n'
     '        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, true);\n'
     '        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, false);\n'
     '    }\n'
     '    window = SDL_CreateWindowWithProperties(props);\n'),
    ('src/sdl_window.cpp', '    SDL_SetWindowMinimumSize(window, 640, 360);\n',
     '    if (!AdvanceRetro::IsEmbedded()) {\n        SDL_SetWindowMinimumSize(window, 640, 360);\n    }\n'),
    ('src/sdl_window.cpp', '    SDL_SetWindowFullscreen(window, EmulatorSettings.IsFullScreen());\n',
     '    SDL_SetWindowFullscreen(window, EmulatorSettings.IsFullScreen() && !AdvanceRetro::IsEmbedded());\n'),
    ('src/sdl_window.cpp', '    Libraries::Ime::InitializeImeKeyboard();\n', '    AdvanceRetro::AttachWindow(window);\n    Libraries::Ime::InitializeImeKeyboard();\n'),
    ('src/sdl_window.cpp', '    controllers.FlushPendingNotifications();\n\n    if (Libraries::Ime::ProcessImeKeyboardEvent(event)) {\n',
     '    controllers.FlushPendingNotifications();\n\n    if (AdvanceRetro::HandleEvent(event)) {\n        return;\n    }\n\n    if (Libraries::Ime::ProcessImeKeyboardEvent(event)) {\n'),
    # quadros mostrados: o contador de FPS e a hora de mostrar a janela
    ('src/core/libraries/videoout/driver.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/core/libraries/videoout/driver.cpp', '    presenter->Present(req.frame);\n', '    presenter->Present(req.frame);\n    AdvanceRetro::CountFrame();\n'),
    # erros: vão para o app, e o programa fecha
    ('src/common/assert.cpp', '#include "common/arch.h"\n', INC + '#include "common/arch.h"\n'),
    ('src/common/assert.cpp', 'void assert_fail_impl() {\n', 'void assert_fail_impl() {\n    AdvanceRetro::ReportCrash("O emulador de PS4 parou por um erro neste jogo.");\n'),
    ('src/core/signals.cpp', '#include "common/arch.h"\n', INC + '#include "common/arch.h"\n'),
    ('src/core/signals.cpp', '        LOG_CRITICAL(Debug, "Unhandled Exception code {:#x} at {}", code, address);\n',
     '        LOG_CRITICAL(Debug, "Unhandled Exception code {:#x} at {}", code, address);\n'
     '        AdvanceRetro::ReportCrash("O emulador de PS4 parou por um erro neste jogo.");\n'),
    # os dois motivos mais comuns de não abrir num PC mais simples: pouca memória e placa de vídeo antiga
    ('src/core/kernel/address_space.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/core/kernel/address_space.cpp', '        ASSERT_MSG(backing_handle, "{}", Common::GetLastErrorMsg());\n',
     '        if (!backing_handle) {\n            AdvanceRetro::ReportCrash("Falta memória livre no PC para abrir este jogo.");\n        }\n'
     '        ASSERT_MSG(backing_handle, "{}", Common::GetLastErrorMsg());\n'),
    ('src/video_core/renderer_vulkan/vk_platform.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/video_core/renderer_vulkan/vk_platform.cpp', '    ASSERT_MSG(instance_result == vk::Result::eSuccess, "Failed to create instance: {}",\n',
     '    if (instance_result != vk::Result::eSuccess) {\n        AdvanceRetro::ReportCrash("Nenhuma placa de vídeo com Vulkan foi encontrada.");\n    }\n' + '    ASSERT_MSG(instance_result == vk::Result::eSuccess, "Failed to create instance: {}",\n'),
    ('src/video_core/renderer_vulkan/vk_instance.cpp', '#include "video_core/renderer_vulkan/vk_instance.h"\n', INC + '#include "video_core/renderer_vulkan/vk_instance.h"\n'),
    ('src/video_core/renderer_vulkan/vk_instance.cpp', '    ASSERT_MSG(num_physical_devices > 0, "No physical devices found");\n',
     '    if (num_physical_devices == 0) {\n        AdvanceRetro::ReportCrash("Nenhuma placa de vídeo com Vulkan foi encontrada.");\n    }\n'
     '    ASSERT_MSG(num_physical_devices > 0, "No physical devices found");\n'),
    ('src/video_core/renderer_vulkan/vk_instance.cpp', '    CreateDevice();\n    CollectPhysicalMemoryInfo();\n',
     '    if (!CreateDevice()) {\n        AdvanceRetro::ReportCrash("A placa de vídeo não tem tudo o que o PS4 pede do Vulkan.");\n    }\n    CollectPhysicalMemoryInfo();\n'),
    ('src/emulator.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/emulator.cpp', '            LOG_CRITICAL(Loader, "kern_execve failed for {}: {}", guest_eboot_path, exec_error);\n',
     '            LOG_CRITICAL(Loader, "kern_execve failed for {}: {}", guest_eboot_path, exec_error);\n'
     '            AdvanceRetro::ReportCrash("Este jogo não abriu: o eboot.bin está incompleto ou ainda está trancado.");\n'),
    # o jogo pediu para abrir de novo (alguns têm um menu que abre outro programa): quem abre é o app
    ('src/emulator.cpp', '[[noreturn]] void Emulator::Relaunch(std::vector<std::string> args) {\n',
     '[[noreturn]] void Emulator::Relaunch(std::vector<std::string> args) {\n    AdvanceRetro::Relaunch(args);\n'),
    # perguntas em inglês de quem vem de uma versão antiga do shadPS4: copia os saves (os antigos ficam) e segue
    ('src/core/emulator_settings.cpp', '#include "common/assert.h"\n', INC + '#include "common/assert.h"\n'),
    ('src/core/user_manager.cpp', '#include <pugixml.hpp>\n', '#include <pugixml.hpp>\n' + INC),
    ('src/core/emulator_settings.cpp', '                if (std::filesystem::exists(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /\n',
     '                if (!AdvanceRetro::IsActive() &&\n                    std::filesystem::exists(Common::FS::GetUserPath(Common::FS::PathType::UserDir) /\n'),
    ('src/core/user_manager.cpp', 'TransferOption AskMigrationOption() {\n', 'TransferOption AskMigrationOption() {\n    if (AdvanceRetro::IsActive()) {\n        return TransferOption::Copy;\n    }\n'),
    # janela do jogo com imagem própria dentro da do app: o Windows só deixa se o programa disser que conhece o Windows 8 ou mais novo
    ('src/dist/shadps4.manifest', '</assembly>', '''  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
    <application>
      <supportedOS Id="{4a2f28e3-53b9-4441-ba9c-d69d4a4a6e38}"/>
      <supportedOS Id="{1f676c76-80e1-4239-95bb-83d0f6d0da78}"/>
      <supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/>
    </application>
  </compatibility>
</assembly>'''),
    # botões das janelas do console que aparecem por cima do jogo
    ('src/core/libraries/system/msgdialog_ui.cpp', '    {2, "Yes", "No"},      // 1 YESNO\n', '    {2, "Sim", "Não"},      // 1 YESNO\n'),
    ('src/core/libraries/system/msgdialog_ui.cpp', '    {2, "OK", "Cancel"},   // 3 OK_CANCEL\n', '    {2, "OK", "Cancelar"},   // 3 OK_CANCEL\n'),
    ('src/core/libraries/system/msgdialog_ui.cpp', '    {2, "Yes", "No"},      // 7 YESNO_FOCUS_NO\n', '    {2, "Sim", "Não"},      // 7 YESNO_FOCUS_NO\n'),
    ('src/core/libraries/system/msgdialog_ui.cpp', '    {2, "OK", "Cancel"},   // 8 OK_CANCEL_FOCUS_CANCEL\n', '    {2, "OK", "Cancelar"},   // 8 OK_CANCEL_FOCUS_CANCEL\n'),
    ('src/core/libraries/save_data/dialog/savedatadialog_ui.cpp', '            if (Button("Yes", BUTTON_SIZE)) {\n', '            if (Button("Sim", BUTTON_SIZE)) {\n'),
    ('src/core/libraries/save_data/dialog/savedatadialog_ui.cpp', '            if (Button("No", BUTTON_SIZE)) {\n', '            if (Button("Não", BUTTON_SIZE)) {\n'),
    ('src/core/libraries/save_data/dialog/savedatadialog_ui.cpp', '    if (Button(sys_state.show_no ? "Yes" : "OK", BUTTON_SIZE)) {\n', '    if (Button(sys_state.show_no ? "Sim" : "OK", BUTTON_SIZE)) {\n'),
    ('src/core/libraries/save_data/dialog/savedatadialog_ui.cpp', '        if (Button("No", BUTTON_SIZE)) {\n    ', '        if (Button("Não", BUTTON_SIZE)) {\n    '),
    ('src/core/devtools/layer.cpp', '"Emulation Paused"', '"Pausado"'),
    # a tecla Ç dos teclados brasileiros
    ('src/input/input_handler.h', '    {"backslash", SDLK_BACKSLASH},\n', '    {"backslash", SDLK_BACKSLASH},\n    {"ccedilla", 0xe7},\n'),
    # arquivos de compilação
    ('CMakeLists.txt', '    src/sdl_window.h\n    src/sdl_window.cpp\n)\n', '    src/sdl_window.h\n    src/sdl_window.cpp\n    src/AdvanceRetro.h\n    src/AdvanceRetro.cpp\n)\n'),
]


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    raiz = sys.argv[1]
    if not os.path.isfile(os.path.join(raiz, 'src', 'emulator.cpp')):
        sys.exit(f'{raiz} não parece o código do shadPS4')
    if not os.path.exists(os.path.join(raiz, 'src', 'AdvanceRetro.cpp')):
        textos, erros = {}, []
        for arq, velho, novo in GANCHOS:
            if arq not in textos:
                with open(os.path.join(raiz, arq), encoding='utf-8', newline='') as f:
                    t = f.read()
                textos[arq] = [t.replace('\r\n', '\n'), '\r\n' in t]
            n = textos[arq][0].count(velho)
            if n != 1:
                erros.append(f'{arq}: o trecho "{velho.strip().splitlines()[0]}" apareceu {n} vezes (esperado: 1)')
                continue
            textos[arq][0] = textos[arq][0].replace(velho, novo)
        if erros:
            sys.exit('O shadPS4 mudou e os ganchos precisam de revisão:\n  ' + '\n  '.join(erros))
        for arq, (t, crlf) in textos.items():
            with open(os.path.join(raiz, arq), 'w', encoding='utf-8', newline='') as f:
                f.write(t.replace('\n', '\r\n') if crlf else t)
        print(f'aplicado: {len(GANCHOS)} ganchos em {len(textos)} arquivos')
    for nome in ('AdvanceRetro.h', 'AdvanceRetro.cpp'):
        with open(os.path.join(AQUI, 'src', nome), encoding='utf-8') as f:
            t = f.read()
        with open(os.path.join(raiz, 'src', nome), 'w', encoding='utf-8', newline='') as f:
            f.write(t)


main()
