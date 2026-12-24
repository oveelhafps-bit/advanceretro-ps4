// SPDX-FileCopyrightText: 2026 AdvanceRetro
// SPDX-License-Identifier: GPL-2.0-or-later

// AdvanceRetro: modo integrado do PS4 (veja AdvanceRetro.h). Escrito com ajuda de IA (AI-assisted).

#include "AdvanceRetro.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include "common/memory_patcher.h"
#include "common/logging/log.h"
#include "common/scm_rev.h"
#include "common/singleton.h"
#include "core/debug_state.h"
#include "core/devtools/layer.h"
#include "core/emulator_settings.h"
#include "core/libraries/audio/audioout.h"
#include "core/user_settings.h"
#include "input/controller.h"
#include "input/input_handler.h"
#include "video_core/renderdoc.h"
#include "video_core/renderer_vulkan/vk_presenter.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

extern std::unique_ptr<Vulkan::Presenter> presenter;

namespace
{
	constexpr size_t MAX_LINE = 4096;
	constexpr int PROTOCOL_VERSION = 2; // do canal do PS4 (o "emu" do hello diz de quem é)

	// ---------------------------------------------------------------------------------------------------------------
	// Canal local: o app é o servidor, nós somos o cliente. Leitura numa thread própria, escrita de qualquer thread.
	// ---------------------------------------------------------------------------------------------------------------
	class Transport
	{
	public:
		~Transport() { Close(); }

		bool Open(const std::string& address)
		{
#ifdef _WIN32
			static constexpr std::string_view prefix = "\\\\.\\pipe\\advanceretro-";
			if (address.size() <= prefix.size() || address.compare(0, prefix.size(), prefix) != 0 || address.size() > 200)
				return false;
			const std::wstring wide(address.begin(), address.end()); // só letras comuns
			for (int attempt = 0; attempt < 2; attempt++)
			{
				m_pipe = CreateFileW(wide.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
				if (m_pipe != INVALID_HANDLE_VALUE)
					break;
				if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(wide.c_str(), 2000))
					return false;
			}
			if (m_pipe == INVALID_HANDLE_VALUE)
				return false;
			m_read_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			m_write_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			m_cancel_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
			if (!m_read_event || !m_write_event || !m_cancel_event)
			{
				Close();
				return false;
			}
			return true;
#else
			static constexpr std::string_view marker = "advanceretro-";
			if (address.empty() || address.front() != '/' || address.find(marker) == std::string::npos)
				return false;
			sockaddr_un sa = {};
			if (address.size() >= sizeof(sa.sun_path))
				return false;
			sa.sun_family = AF_UNIX;
			std::memcpy(sa.sun_path, address.c_str(), address.size());
			m_fd = socket(AF_UNIX, SOCK_STREAM, 0);
			if (m_fd < 0)
				return false;
			fcntl(m_fd, F_SETFD, FD_CLOEXEC);
			if (connect(m_fd, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa)) != 0 || pipe(m_cancel_pipe) != 0)
			{
				Close();
				return false;
			}
			return true;
#endif
		}

		void Close()
		{
#ifdef _WIN32
			if (m_pipe != INVALID_HANDLE_VALUE)
				CloseHandle(m_pipe);
			m_pipe = INVALID_HANDLE_VALUE;
			for (HANDLE* h : {&m_read_event, &m_write_event, &m_cancel_event})
			{
				if (*h)
					CloseHandle(*h);
				*h = nullptr;
			}
#else
			if (m_fd >= 0)
				close(m_fd);
			m_fd = -1;
			for (int& fd : m_cancel_pipe)
			{
				if (fd >= 0)
					close(fd);
				fd = -1;
			}
#endif
		}

		// >0: bytes lidos; 0: o app fechou o canal; -1: erro ou leitura cancelada
		int Read(char* buf, int size)
		{
#ifdef _WIN32
			for (;;)
			{
				OVERLAPPED ov = {};
				ov.hEvent = m_read_event;
				ResetEvent(m_read_event);
				DWORD got = 0;
				if (!ReadFile(m_pipe, buf, static_cast<DWORD>(size), nullptr, &ov))
				{
					const DWORD err = GetLastError();
					if (err == ERROR_BROKEN_PIPE)
						return 0;
					if (err != ERROR_IO_PENDING)
						return -1;
					const HANDLE waits[2] = {m_read_event, m_cancel_event};
					if (WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0)
					{
						CancelIoEx(m_pipe, &ov);
						GetOverlappedResult(m_pipe, &ov, &got, TRUE);
						return -1;
					}
				}
				if (!GetOverlappedResult(m_pipe, &ov, &got, FALSE))
					return (GetLastError() == ERROR_BROKEN_PIPE) ? 0 : -1;
				if (got > 0)
					return static_cast<int>(got);
			}
#else
			for (;;)
			{
				pollfd fds[2] = {{m_fd, POLLIN, 0}, {m_cancel_pipe[0], POLLIN, 0}};
				if (poll(fds, 2, -1) < 0)
				{
					if (errno == EINTR)
						continue;
					return -1;
				}
				if (fds[1].revents)
					return -1;
				const ssize_t got = recv(m_fd, buf, static_cast<size_t>(size), 0);
				if (got < 0 && errno == EINTR)
					continue;
				return (got < 0) ? -1 : static_cast<int>(got);
			}
#endif
		}

		void CancelRead()
		{
#ifdef _WIN32
			if (m_cancel_event)
				SetEvent(m_cancel_event);
#else
			if (m_cancel_pipe[1] >= 0)
			{
				const char b = 1;
				[[maybe_unused]] const ssize_t ignored = write(m_cancel_pipe[1], &b, 1);
			}
#endif
		}

		bool Write(std::string_view data)
		{
			std::unique_lock lock(m_write_mutex);
			size_t off = 0;
			while (off < data.size())
			{
#ifdef _WIN32
				if (m_pipe == INVALID_HANDLE_VALUE)
					return false;
				OVERLAPPED ov = {};
				ov.hEvent = m_write_event;
				ResetEvent(m_write_event);
				DWORD written = 0;
				if (!WriteFile(m_pipe, data.data() + off, static_cast<DWORD>(data.size() - off), nullptr, &ov) &&
					GetLastError() != ERROR_IO_PENDING)
					return false;
				if (!GetOverlappedResult(m_pipe, &ov, &written, TRUE))
					return false;
				off += written;
#else
				if (m_fd < 0)
					return false;
#ifdef MSG_NOSIGNAL
				const ssize_t written = send(m_fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
#else
				const ssize_t written = send(m_fd, data.data() + off, data.size() - off, 0);
#endif
				if (written < 0)
				{
					if (errno == EINTR)
						continue;
					return false;
				}
				off += static_cast<size_t>(written);
#endif
			}
			return true;
		}

	private:
#ifdef _WIN32
		HANDLE m_pipe = INVALID_HANDLE_VALUE;
		HANDLE m_read_event = nullptr;
		HANDLE m_write_event = nullptr;
		HANDLE m_cancel_event = nullptr;
#else
		int m_fd = -1;
		int m_cancel_pipe[2] = {-1, -1};
#endif
		std::mutex m_write_mutex;
	};

	struct State
	{
		std::string address;
		unsigned long long parent = 0;
		bool requested = false;

		Transport transport;
		std::atomic_bool connected{false};
		std::atomic_bool finished{false}; // já mandou o "bye"
		std::atomic<unsigned> frames{0};
		std::atomic_bool drawn{false}; // o jogo já mostrou o primeiro quadro

		// comandos lidos do canal, esperando a thread principal
		std::mutex queue_mutex;
		std::deque<std::string> queue;
		std::atomic<Uint32> event_type{0}; // evento do SDL que acorda a thread principal (0: ainda não há janela)
		std::atomic_bool channel_lost{false};

		// só a thread principal mexe daqui para baixo
		SDL_Window* window = nullptr;
		bool stopping = false;
		bool shown = false;
		bool have_bounds = false;
		bool hidden = false;
		bool hide_cursor = false;
		bool running_sent = false;
		int bx = 0, by = 0, bw = 1, bh = 1; // pixels físicos, relativos à área do app
	};

	// nunca é destruído: as threads daqui podem estar no meio de alguma coisa quando o programa termina
	State& s_state = *new State;

	// ---------------------------------------------------------------------------------------------------------------
	// JSON (só o que mandamos: textos curtos, números e booleanos)
	// ---------------------------------------------------------------------------------------------------------------
	std::string JsonString(std::string_view v)
	{
		std::string out;
		out.reserve(v.size() + 2);
		out.push_back('"');
		for (const char ch : v)
		{
			const unsigned char c = static_cast<unsigned char>(ch);
			switch (c)
			{
				case '"': out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (c < 0x20)
					{
						char esc[8];
						std::snprintf(esc, sizeof(esc), "\\u%04x", c);
						out += esc;
					}
					else
					{
						out.push_back(ch);
					}
					break;
			}
		}
		out.push_back('"');
		return out;
	}

	// sem printf: no Windows em português ele escreveria a vírgula no lugar do ponto, e o app recusaria a linha
	std::string JsonNumber(double v)
	{
		if (!std::isfinite(v) || v < 0.0 || v > 1e9)
			v = 0.0;
		const unsigned long long cents = static_cast<unsigned long long>(std::llround(v * 100.0));
		const std::string frac = std::to_string(cents % 100);
		return std::to_string(cents / 100) + (frac.size() < 2 ? ".0" : ".") + frac;
	}

	void Send(const std::string& json)
	{
		if (!s_state.connected.load(std::memory_order_acquire) || json.size() + 1 > MAX_LINE)
			return;
		std::string line = json;
		line.push_back('\n');
		if (!s_state.transport.Write(line))
			s_state.connected.store(false, std::memory_order_release);
	}

	void SendAck(std::string_view cmd) { Send("{\"ev\":\"ack\",\"cmd\":" + JsonString(cmd) + "}"); }

	void SendError(std::string_view cmd, std::string_view message)
	{
		// o comando volta sem caracteres estranhos e curto (o app mostra só um resumo)
		std::string safe;
		for (const char c : cmd.substr(0, 32))
			safe.push_back((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ? c : '?');
		Send("{\"ev\":\"error\",\"cmd\":" + JsonString(safe) + ",\"message\":" + JsonString(message.substr(0, 200)) + "}");
	}

	void SendState(const char* state)
	{
		// só o código do jogo (ex.: CUSA00001); qualquer outra coisa vai vazia
		std::string id = MemoryPatcher::g_game_serial;
		if (id.size() > 16 || !std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }))
			id.clear();
		Send(std::string("{\"ev\":\"state\",\"state\":\"") + state + "\",\"game\":" + JsonString(id) + "}");
	}

	// "bye" e fim do canal, uma vez só
	void Finish()
	{
		if (s_state.finished.exchange(true))
			return;
		Send("{\"ev\":\"bye\"}");
		s_state.connected.store(false, std::memory_order_release);
	}

	// corta em no máximo `max` bytes sem partir uma letra acentuada no meio
	std::string Shorten(std::string text, size_t max)
	{
		if (text.size() <= max)
			return text;
		while (max > 0 && (static_cast<unsigned char>(text[max]) & 0xC0) == 0x80)
			max--;
		text.resize(max);
		return text;
	}

	std::optional<int> ParseInt(std::string_view s, int min, int max)
	{
		if (s.empty() || s.size() > 6)
			return std::nullopt;
		bool neg = false;
		size_t i = 0;
		if (s[0] == '-')
		{
			neg = true;
			i = 1;
			if (s.size() == 1)
				return std::nullopt;
		}
		int v = 0;
		for (; i < s.size(); i++)
		{
			if (s[i] < '0' || s[i] > '9')
				return std::nullopt;
			v = v * 10 + (s[i] - '0');
		}
		if (neg)
			v = -v;
		if (v < min || v > max)
			return std::nullopt;
		return v;
	}

	std::vector<std::string_view> SplitWords(std::string_view line)
	{
		std::vector<std::string_view> words;
		size_t i = 0;
		while (i < line.size() && words.size() < 8)
		{
			while (i < line.size() && line[i] == ' ')
				i++;
			const size_t start = i;
			while (i < line.size() && line[i] != ' ')
				i++;
			if (i > start)
				words.push_back(line.substr(start, i - start));
		}
		return words;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Pausa. O shadPS4 congela as threads do jogo onde elas estiverem. No Windows, se uma delas parar no meio de um pedido de
	// memória, qualquer outra parte do programa que pedir memória fica esperando para sempre, e nem o "continuar" chegaria.
	// Por isso, depois de pausar, uma thread à parte confere se a memória responde; se não, solta o jogo e tenta de novo.
	// ---------------------------------------------------------------------------------------------------------------
	class MemoryProbe
	{
	public:
		void Start()
		{
			std::thread([this] {
				for (;;)
				{
					{
						std::unique_lock lock(m_mutex);
						m_cv.wait(lock, [this] { return m_asked; });
						m_asked = false;
					}
					// tamanhos diferentes caem em partes diferentes do gerenciador de memória
					for (const size_t size : {24u, 200u, 3000u, 40000u, 700000u})
					{
						void* volatile p = std::malloc(size);
						std::free(p);
					}
					m_done.store(true, std::memory_order_release);
				}
			}).detach();
		}

		bool Answers()
		{
			m_done.store(false, std::memory_order_release);
			{
				std::lock_guard lock(m_mutex);
				m_asked = true;
			}
			m_cv.notify_one();
			for (int i = 0; i < 60; i++)
			{
				if (m_done.load(std::memory_order_acquire))
					return true;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
			return false;
		}

	private:
		std::mutex m_mutex;
		std::condition_variable m_cv;
		bool m_asked = false;
		std::atomic_bool m_done{false};
	};

	MemoryProbe& s_probe = *new MemoryProbe;

	bool PauseGame()
	{
		for (int attempt = 0; attempt < 40; attempt++)
		{
			DebugState.PauseGuestThreads();
			if (s_probe.Answers())
				return true;
			DebugState.ResumeGuestThreads();
			std::this_thread::sleep_for(std::chrono::milliseconds(3));
		}
		return false;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Janela do jogo dentro da do app
	// ---------------------------------------------------------------------------------------------------------------
#ifdef _WIN32
	HWND NativeWindow()
	{
		return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(s_state.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
	}

	bool EmbedWindow()
	{
		const HWND hwnd = NativeWindow(), parent = reinterpret_cast<HWND>(static_cast<uintptr_t>(s_state.parent));
		if (!hwnd || !IsWindow(parent))
			return false;
		LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
		style &= ~static_cast<LONG_PTR>(WS_POPUP | WS_OVERLAPPEDWINDOW);
		SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
		if (!SetParent(hwnd, parent))
			return false;
		// a janela do app (Chromium) não guarda uma imagem própria no Windows, e o que o Vulkan desenha do jeito comum numa janela
		// dentro dela não aparece. "Em camadas", a do jogo passa a ter a imagem dela (pede o Windows 8 no manifesto do programa)
		SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED);
		if (!SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA))
			LOG_ERROR(Frontend, "AdvanceRetro: a janela do jogo ficou sem imagem própria (erro {})", GetLastError());
		SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
		return true;
	}

	// HWND_TOP: ao mudar de tamanho, o Chromium do app põe a janela invisível dele por cima da nossa, e os cliques iriam para o app
	void PlaceWindow()
	{
		SetWindowPos(NativeWindow(), HWND_TOP, s_state.bx, s_state.by, s_state.bw, s_state.bh, SWP_NOOWNERZORDER | SWP_NOACTIVATE);
	}

	void ShowNative(bool show)
	{
		ShowWindow(NativeWindow(), show ? SW_SHOWNA : SW_HIDE);
		if (show)
			SetFocus(NativeWindow());
	}

	void FocusNative()
	{
		if (GetFocus() != NativeWindow())
			SetFocus(NativeWindow());
	}
#else
	// o X11 só é usado nos testes: as poucas funções vêm da biblioteca que o SDL já carregou
	struct X11
	{
		int (*reparent)(void*, unsigned long, unsigned long, int, int) = nullptr;
		int (*move)(void*, unsigned long, int, int, unsigned, unsigned) = nullptr;
		int (*map)(void*, unsigned long) = nullptr;
		int (*unmap)(void*, unsigned long) = nullptr;
		int (*focus)(void*, unsigned long, int, unsigned long) = nullptr;
		int (*flush)(void*) = nullptr;
		void* display = nullptr;
		unsigned long window = 0;
	};
	X11 s_x11;

	bool EmbedWindow()
	{
		const SDL_PropertiesID props = SDL_GetWindowProperties(s_state.window);
		s_x11.display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
		s_x11.window = static_cast<unsigned long>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
		void* lib = dlopen("libX11.so.6", RTLD_NOW);
		if (!s_x11.display || !s_x11.window || !lib)
			return false;
		const auto load = [lib](auto& fn, const char* name) { fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name)); return fn != nullptr; };
		if (!load(s_x11.reparent, "XReparentWindow") || !load(s_x11.move, "XMoveResizeWindow") || !load(s_x11.map, "XMapRaised") ||
			!load(s_x11.unmap, "XUnmapWindow") || !load(s_x11.focus, "XSetInputFocus") || !load(s_x11.flush, "XFlush"))
			return false;
		s_x11.reparent(s_x11.display, s_x11.window, static_cast<unsigned long>(s_state.parent), 0, 0);
		s_x11.flush(s_x11.display);
		return true;
	}

	void PlaceWindow()
	{
		s_x11.move(s_x11.display, s_x11.window, s_state.bx, s_state.by, static_cast<unsigned>(s_state.bw), static_cast<unsigned>(s_state.bh));
		s_x11.flush(s_x11.display);
	}

	void FocusNative()
	{
		s_x11.focus(s_x11.display, s_x11.window, 2 /* RevertToParent */, 0);
		s_x11.flush(s_x11.display);
	}

	void ShowNative(bool show)
	{
		(show ? s_x11.map : s_x11.unmap)(s_x11.display, s_x11.window);
		s_x11.flush(s_x11.display);
	}
#endif

	void ApplyCursor()
	{
		if (!s_state.window || !AdvanceRetro::IsEmbedded())
			return;
		if (s_state.hide_cursor)
			SDL_HideCursor();
		else
			SDL_ShowCursor();
	}

	// a janela aparece quando o jogo já tem imagem, o app já disse o lugar dela e o menu do app não está aberto
	void ShowIfReady()
	{
		if (!s_state.window || !AdvanceRetro::IsEmbedded() || !s_state.drawn.load() || !s_state.have_bounds || s_state.hidden)
			return;
		PlaceWindow();
		if (!s_state.shown)
		{
			s_state.shown = true;
			ShowNative(true);
		}
	}

	void PushQuit()
	{
		SDL_Event event{};
		event.type = SDL_EVENT_QUIT;
		SDL_PushEvent(&event);
	}

	void StopGame()
	{
		if (s_state.stopping)
			return;
		s_state.stopping = true;
		// parado no menu de pausa: volta a rodar, para as threads do jogo não ficarem presas na saída
		DebugState.ResumeGuestThreads();
		// se a saída travar, não deixa um programa invisível aberto atrás do app
		std::thread([] {
			std::this_thread::sleep_for(std::chrono::seconds(8));
			Finish();
			std::_Exit(0);
		}).detach();
		PushQuit();
	}

	struct Setting
	{
		std::string_view key;
		int min, max;
		void (*apply)(int);
	};

	// podem mudar com o jogo aberto
	const Setting SETTINGS[] = {
		{"volume", 0, 100, [](int v) { EmulatorSettings.SetVolumeSlider(v, false); EmulatorSettings.SetVolumeSlider(v, true); Libraries::AudioOut::AdjustVol(); }},
		{"upscaler", 0, 1, [](int v) { if (presenter) presenter->GetFsrSettingsRef().enable = v != 0; }},
		// 0 = sem nitidez; o número do FSR anda ao contrário (0 é o mais forte)
		{"sharpen", 0, 100, [](int v) { if (presenter) { auto& fsr = presenter->GetFsrSettingsRef(); fsr.use_rcas = v > 0; fsr.rcas_attenuation = (100 - v) / 100.0f * 2.0f; } }},
		{"show_fps", 0, 1, [](int v) { Overlay::SetSimpleFps(v != 0); }},
		{"cursor", 0, 1, [](int v) { s_state.hide_cursor = v == 0; ApplyCursor(); }},
	};

	// "input": botões de quem está jogando de longe (o amigo ou o celular). Vem o estado inteiro; só o que mudou mexe no
	// controle, para não atrapalhar quem está com as mãos no PC. O jogador que não existia entra como mais um usuário do console
	struct RemotePad
	{
		bool on = false, joined = false;
		int mask = 0;
		int axes[4] = {128, 128, 128, 128};
	};
	RemotePad s_remote[4];

	bool RemoteInput(int player, bool on, int mask, const int (&axes)[4])
	{
		using Button = Libraries::Pad::OrbisPadButtonDataOffset;
		// na ordem do protocolo: ✕ □ SELECT START ↑ ↓ ← → ○ △ L1 R1 L2 R2 L3 R3 (o SELECT é o painel de toque apertado)
		static constexpr Button BUTTONS[16] = {Button::Cross, Button::Square, Button::TouchPad, Button::Options, Button::Up, Button::Down,
			Button::Left, Button::Right, Button::Circle, Button::Triangle, Button::L1, Button::R1, Button::L2, Button::R2, Button::L3, Button::R3};
		static constexpr Input::Axis AXES[4] = {Input::Axis::LeftX, Input::Axis::LeftY, Input::Axis::RightX, Input::Axis::RightY};
		RemotePad& r = s_remote[player - 1];
		auto& controllers = *Common::Singleton<Input::GameControllers>::Instance();
		auto* pad = controllers[player - 1];
		if (!on && !r.on)
			return true;
		if (on && pad->user_id == -1)
		{
			User* user = UserManagement.GetUserByPlayerIndex(player);
			if (!user)
				return false;
			pad->user_id = user->user_id;
			pad->ConnectController(nullptr);
			UserManagement.LoginUser(user, player);
			r = {};
			r.joined = true;
		}
		r.on = on;
		for (int i = 0; i < 16; i++)
		{
			const bool now = (mask >> i) & 1, before = (r.mask >> i) & 1;
			if (now == before)
				continue;
			pad->Button(BUTTONS[i], now);
			if (BUTTONS[i] == Button::L2 || BUTTONS[i] == Button::R2)
				pad->Axis(BUTTONS[i] == Button::L2 ? Input::Axis::TriggerLeft : Input::Axis::TriggerRight, now ? 255 : 0, false);
		}
		for (int i = 0; i < 4; i++)
		{
			if (axes[i] != r.axes[i])
				pad->Axis(AXES[i], axes[i], false);
			r.axes[i] = axes[i];
		}
		r.mask = mask;
		// saiu: o usuário que entrou só para ele também sai (a não ser que alguém tenha ligado um controle no lugar)
		if (!on && r.joined && !pad->m_sdl_gamepad)
		{
			UserManagement.LogoutUser(UserManagement.GetUserByID(pad->user_id));
			pad->DisconnectController();
			pad->user_id = -1;
		}
		if (!on)
			r = {};
		return true;
	}

	void HandleCommand(const std::string& line)
	{
		const std::vector<std::string_view> w = SplitWords(line);
		if (w.empty())
			return;
		const std::string_view cmd = w[0];
		const size_t n = w.size();

		if (n == 1 && cmd == "pause")
		{
			if (s_state.stopping)
				return;
			if (DebugState.IsGuestThreadsPaused() || PauseGame())
			{
				SendAck(cmd);
				SendState("paused");
			}
			else
			{
				SendError(cmd, "não foi possível pausar agora");
			}
		}
		else if (n == 1 && cmd == "resume")
		{
			DebugState.ResumeGuestThreads();
			SendAck(cmd);
			SendState("running");
		}
		else if (n == 1 && cmd == "stop")
		{
			SendAck(cmd);
			StopGame();
		}
		else if (n == 1 && (cmd == "show" || cmd == "hide"))
		{
			s_state.hidden = (cmd == "hide");
			if (s_state.hidden && s_state.shown)
			{
				// as teclas apertadas vão ser soltas na janela do app: sem isto, ficariam presas no jogo na volta
				SDL_ResetKeyboard();
				s_state.shown = false;
				ShowNative(false);
			}
			else if (!s_state.hidden)
			{
				ShowIfReady();
			}
			SendAck(cmd);
		}
		else if (n == 1 && cmd == "ping")
		{
			SendAck(cmd);
		}
		else if (n == 1 && cmd == "pads")
		{
			Input::ParseInputConfig(MemoryPatcher::g_game_serial);
			SendAck(cmd);
		}
		else if ((n == 7 || (n == 3 && w[2] == "off")) && cmd == "input")
		{
			// sem "ack": chegam dezenas por segundo
			const auto player = ParseInt(w[1], 1, 4);
			const auto mask = n == 3 ? std::optional<int>(0) : ParseInt(w[2], 0, 65535);
			int axes[4] = {128, 128, 128, 128};
			bool ok = player && mask;
			for (size_t i = 3; ok && i < n; i++)
			{
				const auto v = ParseInt(w[i], 0, 255);
				ok = v.has_value();
				axes[i - 3] = v.value_or(128);
			}
			if (!ok || !RemoteInput(*player, n == 7, *mask, axes))
				SendError(cmd, "botões inválidos");
		}
		else if (n == 1 && cmd == "screenshot")
		{
			VideoCore::RequestScreenshot(VideoCore::ScreenshotRequest::GameOnly);
			SendAck(cmd);
		}
		else if (n == 5 && cmd == "bounds")
		{
			const auto x = ParseInt(w[1], -16384, 16384), y = ParseInt(w[2], -16384, 16384);
			const auto width = ParseInt(w[3], 1, 16384), height = ParseInt(w[4], 1, 16384);
			if (!x || !y || !width || !height)
			{
				SendError(cmd, "posição inválida");
				return;
			}
			s_state.bx = *x;
			s_state.by = *y;
			s_state.bw = *width;
			s_state.bh = *height;
			const bool first = !s_state.have_bounds;
			s_state.have_bounds = true;
			if (s_state.window && AdvanceRetro::IsEmbedded())
				PlaceWindow();
			if (first)
				ShowIfReady();
			SendAck(cmd);
		}
		else if (n == 3 && cmd == "set")
		{
			const auto* it = std::find_if(std::begin(SETTINGS), std::end(SETTINGS), [&](const Setting& s) { return s.key == w[1]; });
			if (it == std::end(SETTINGS))
			{
				SendError(cmd, "configuração desconhecida");
				return;
			}
			const auto value = ParseInt(w[2], it->min, it->max);
			if (!value)
			{
				SendError(cmd, "valor fora do limite");
				return;
			}
			it->apply(*value);
			SendAck(cmd);
		}
		else
		{
			SendError(cmd, "comando desconhecido");
		}
	}

	void DrainCommands()
	{
		for (;;)
		{
			std::string line;
			{
				std::lock_guard lock(s_state.queue_mutex);
				if (s_state.queue.empty())
					break;
				line = std::move(s_state.queue.front());
				s_state.queue.pop_front();
			}
			HandleCommand(line);
		}
		if (s_state.channel_lost.load() && !s_state.stopping)
		{
			LOG_WARNING(Frontend, "AdvanceRetro: o canal com o app fechou; encerrando o jogo");
			StopGame();
		}
	}

	void WakeMainThread()
	{
		const Uint32 type = s_state.event_type.load();
		if (!type)
			return;
		SDL_Event event{};
		event.type = type;
		SDL_PushEvent(&event);
	}

	void ReaderThread()
	{
		std::string buffer;
		char chunk[1024];
		bool bad = false;
		while (!bad)
		{
			const int got = s_state.transport.Read(chunk, sizeof(chunk));
			if (got <= 0)
				break;
			buffer.append(chunk, static_cast<size_t>(got));
			size_t pos;
			while (!bad && (pos = buffer.find('\n')) != std::string::npos)
			{
				std::string line = buffer.substr(0, pos);
				buffer.erase(0, pos + 1);
				if (!line.empty() && line.back() == '\r')
					line.pop_back();
				bad = line.size() > MAX_LINE;
				if (bad || line.empty())
					continue;
				// ainda abrindo (sem janela): sair não pode esperar
				if (line == "stop" && !s_state.event_type.load())
				{
					SendAck("stop");
					Finish();
					std::_Exit(0);
				}
				{
					std::lock_guard lock(s_state.queue_mutex);
					s_state.queue.push_back(std::move(line));
				}
				WakeMainThread();
			}
			bad = bad || buffer.size() > MAX_LINE;
		}
		// o app fechou o canal (ou caiu): fecha o jogo
		s_state.connected.store(false, std::memory_order_release);
		if (!s_state.event_type.load())
			std::_Exit(0);
		s_state.channel_lost.store(true);
		WakeMainThread();
	}

	// a cada segundo: quadros por segundo e, até a primeira imagem, o aviso de que está abrindo
	void PerfThread()
	{
		auto last = std::chrono::steady_clock::now();
		Send("{\"ev\":\"progress\",\"text\":\"opening\",\"done\":0,\"total\":0}");
		for (;;)
		{
			std::this_thread::sleep_for(std::chrono::seconds(1));
			const auto now = std::chrono::steady_clock::now();
			const double seconds = std::chrono::duration<double>(now - last).count();
			last = now;
			const unsigned frames = s_state.frames.exchange(0);
			if (s_state.drawn.load() && !DebugState.IsGuestThreadsPaused())
				Send("{\"ev\":\"perf\",\"fps\":" + JsonNumber(frames / seconds) + ",\"vps\":" + std::to_string(EmulatorSettings.GetVblankFrequency()) + "}");
		}
	}

	bool Connect()
	{
		// a senha vem do ambiente e sai dele logo depois (não passa para outros programas nem para o jogo)
		const char* env = std::getenv("AR_IPC_TOKEN");
		const std::string token = env ? env : "";
#ifdef _WIN32
		_putenv_s("AR_IPC_TOKEN", "");
#else
		unsetenv("AR_IPC_TOKEN");
#endif
		if (token.empty() || token.size() > 128 || !s_state.transport.Open(s_state.address))
			return false;
		s_state.connected.store(true, std::memory_order_release);
		Send("{\"ev\":\"hello\",\"token\":" + JsonString(token) + ",\"emu\":\"shadps4\",\"version\":" + JsonString(Shorten(Common::g_version, 60)) +
			",\"embedded\":" + (AdvanceRetro::IsEmbedded() ? "true" : "false") + ",\"proto\":" + std::to_string(PROTOCOL_VERSION) + "}");
		return true;
	}
}

void AdvanceRetro::Start(int& argc, char** argv)
{
	int out = 1;
	for (int i = 1; i < argc; i++)
	{
		const std::string_view arg = argv[i];
		if (arg == "--")
		{
			while (i < argc)
				argv[out++] = argv[i++];
		}
		else if (arg == "--ar-ipc" && i + 1 < argc)
		{
			s_state.address = argv[++i];
			s_state.requested = !s_state.address.empty();
		}
		else if (arg == "--ar-parent" && i + 1 < argc)
		{
			char* end = nullptr;
			const unsigned long long handle = std::strtoull(argv[++i], &end, 10);
			s_state.parent = end && !*end ? handle : 0;
		}
		else
		{
			argv[out++] = argv[i];
		}
	}
	if (out < argc)
	{
		argc = out;
		argv[argc] = nullptr;
	}
	if (!s_state.requested)
		return;
	if (!Connect())
	{
		std::fprintf(stderr, "AdvanceRetro: could not connect to the app\n");
		s_state.requested = false;
		return;
	}
	SendState("starting");
	s_probe.Start();
	std::thread(ReaderThread).detach();
	std::thread(PerfThread).detach();
	std::at_quick_exit(Finish);
}

bool AdvanceRetro::IsActive()
{
	return s_state.requested;
}

bool AdvanceRetro::IsEmbedded()
{
	return s_state.requested && s_state.parent != 0;
}

void AdvanceRetro::AttachWindow(SDL_Window* window)
{
	if (!IsActive())
		return;
	s_state.window = window;
	if (IsEmbedded() && !EmbedWindow())
	{
		LOG_ERROR(Frontend, "AdvanceRetro: a janela do app não aceitou a do jogo; ele abre na janela do shadPS4");
		s_state.parent = 0;
		SDL_ShowWindow(window);
	}
	ApplyCursor();
	s_state.event_type.store(SDL_RegisterEvents(1));
	WakeMainThread(); // o que o app mandou enquanto não havia janela
}

void AdvanceRetro::CountFrame()
{
	if (!IsActive())
		return;
	s_state.frames.fetch_add(1, std::memory_order_relaxed);
	if (!s_state.drawn.exchange(true))
		WakeMainThread();
}

bool AdvanceRetro::HandleEvent(const SDL_Event& event)
{
	if (!IsActive())
		return false;
	const auto send_key = [](int number) { Send("{\"ev\":\"key\",\"key\":\"F" + std::to_string(number) + "\"}"); };

	if (event.type == s_state.event_type.load())
	{
		DrainCommands();
		if (s_state.drawn.load() && !s_state.running_sent)
		{
			s_state.running_sent = true;
			Send("{\"ev\":\"progress\",\"text\":\"\",\"done\":0,\"total\":0}");
			SendState("running");
			ShowIfReady();
		}
		return true;
	}

	switch (event.type)
	{
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
	{
		// Esc (menu do app) e F1 a F12 (sair, tela cheia...) vão para o app; as outras teclas são do jogo
		const bool function_key = event.key.scancode >= SDL_SCANCODE_F1 && event.key.scancode <= SDL_SCANCODE_F12;
		if (event.key.scancode != SDL_SCANCODE_ESCAPE && !function_key)
			return false;
		if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
		{
			if (function_key)
				send_key(event.key.scancode - SDL_SCANCODE_F1 + 1);
			else
				Send("{\"ev\":\"escape\"}");
		}
		return true;
	}
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
		if (!IsEmbedded())
			return false;
		FocusNative(); // clicar no jogo devolve o teclado a ele
		if (event.button.button == SDL_BUTTON_LEFT && event.button.clicks == 2)
			send_key(11); // clique duplo: tela cheia do app
		return false;
	case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
	case SDL_EVENT_GAMEPAD_BUTTON_UP:
		// botão PS: quem abre o menu é o app
		if (event.gbutton.button != SDL_GAMEPAD_BUTTON_GUIDE)
			return false;
		if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
			Send("{\"ev\":\"escape\"}");
		return true;
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
	case SDL_EVENT_QUIT:
		if (!IsEmbedded() || s_state.stopping)
			return false;
		send_key(10); // Alt+F4 no jogo: quem decide é o app
		return true;
	default:
		return false;
	}
}

void AdvanceRetro::ReportCrash(std::string_view message)
{
	if (!IsActive())
		return;
	Send("{\"ev\":\"error\",\"cmd\":\"aviso\",\"message\":" + JsonString(Shorten(std::string(message), 180)) + "}");
	Finish();
	Common::Log::Flush();
#ifdef _WIN32
	TerminateProcess(GetCurrentProcess(), 1);
#endif
	std::_Exit(1);
}

void AdvanceRetro::Relaunch(const std::vector<std::string>& args)
{
	if (!IsActive())
		return;
	std::string json = "{\"ev\":\"restart\",\"args\":[";
	for (size_t i = 0; i < args.size(); i++)
		json += (i ? "," : "") + JsonString(args[i]);
	Send(json + "]}");
	Finish();
	std::_Exit(0);
}
