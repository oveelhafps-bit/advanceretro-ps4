// O emulador compilado, com o modo integrado, dentro de uma janela do Electron, sem placa de vídeo. O "jogo" é o programa
// livre de teste/jogo ("Teste do PS4"): azul = sem save, verde = achou o save, vermelho = X apertado, amarelo = OPTIONS
// (grava o save); o quadrado branco anda com o direcional. Variáveis:
//   SHADPS4 = o programa compilado; JOGO = pasta do "Teste do PS4"; SAIDA = pasta das fotos
//   IGNORA, SAVES, PRIORIDADE = 1: abre como o app abre
//   MODO = captura | longe | teclas | pausado | queda | trancado (testes curtos)
// Linux: xvfb-run -a -s "-screen 0 1000x640x24" electron --no-sandbox teste/janela.cjs (pede imagemagick e xdotool)
// Windows: electron teste\janela.cjs. O teste escreve na pasta "user" ao lado do programa: use uma cópia.
const { app, BrowserWindow, nativeImage } = require('electron'); const { spawn, execFileSync } = require('child_process'); const fs = require('fs'), path = require('path');
const net = require('net'), os = require('os'), crypto = require('crypto');
const WIN = process.platform === 'win32';

// o lado do app no canal: uma conexão só, e a primeira linha tem de ser o "hello" com a senha certa
function createSession({ onEvent, onClose }) {
  const id = crypto.randomUUID(), token = crypto.randomBytes(24).toString('hex'), address = WIN ? `\\\\.\\pipe\\advanceretro-${id}` : path.join(os.tmpdir(), `advanceretro-${id}.sock`);
  let sock = null, pronto = false, oi; const ready = new Promise(r => { oi = r; });
  const srv = net.createServer(s => {
    if (sock) return s.destroy(); sock = s; s.setEncoding('utf8'); let b = '';
    s.on('data', d => { b += d; let i; while ((i = b.indexOf('\n')) >= 0) { const e = JSON.parse(b.slice(0, i)); b = b.slice(i + 1); if (pronto) onEvent(e); else if (e.ev === 'hello' && e.token === token) { pronto = true; delete e.token; oi(e); } else s.destroy(); } });
    s.on('error', () => {}); s.on('close', () => { pronto = false; onClose('desconectou'); });
  }); srv.listen(address);
  return { address, token, ready, raw: l => { if (pronto) sock.write(l + '\n'); }, close: () => { if (sock) sock.destroy(); srv.close(); } };
}
const { SHADPS4, JOGO, MODO } = process.env, SAIDA = process.env.SAIDA || path.join(os.tmpdir(), 'ar-ps4'), PASTA = path.dirname(SHADPS4), USER = path.join(PASTA, 'user');
const sleep = ms => new Promise(r => setTimeout(r, ms)), ps = c => execFileSync('powershell', ['-NoProfile', '-Command', c], { timeout: 60000 });
const foto = n => {
  const arq = path.join(SAIDA, n + '.png');
  if (!WIN) { execFileSync('import', ['-window', 'root', arq]); return arq; }
  try { ps(`Add-Type -AssemblyName System.Windows.Forms,System.Drawing; $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds; $i=New-Object System.Drawing.Bitmap $b.Width,$b.Height; [System.Drawing.Graphics]::FromImage($i).CopyFromScreen(0,0,0,0,$i.Size); $i.Save('${arq}')`); } catch { console.log('    sem foto', n); }
  return arq;
};
// cor de um ponto da tela: r,g,b
function cor(arq, x, y) { const i = nativeImage.createFromPath(arq), L = i.getSize().width; if (!L) return [0, 0, 0]; const b = i.toBitmap(), k = (y * L + x) * 4; return [b[k + 2], b[k + 1], b[k]]; }
const nomeCor = ([r, g, b]) => (r > 150 && g > 120 && b < 110 ? 'amarelo' : r > 120 && g < 100 && b < 100 ? 'vermelho' : b > 90 && b > r + 30 && b > g + 20 ? 'azul' : g > 80 && g > r + 30 && g > b + 20 ? 'verde' : 'outra') + ` (${r},${g},${b})`;
const janelas = pai => {
  if (!WIN) return;
  try {
    console.log(ps(`Add-Type -TypeDefinition 'using System; using System.Text; using System.Runtime.InteropServices; public class J { public delegate bool F(IntPtr h, IntPtr l); [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr p, F f, IntPtr l); [DllImport("user32.dll")] static extern int GetClassName(IntPtr h, StringBuilder s, int n); [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h); public struct R { public int a, b, c, d; } [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out R r); [DllImport("user32.dll")] static extern int GetWindowLong(IntPtr h, int i); public static void V(IntPtr p) { EnumChildWindows(p, (h, l) => { var s = new StringBuilder(200); GetClassName(h, s, 200); R r; GetWindowRect(h, out r); Console.WriteLine("    janela " + h + " " + s + " visivel=" + IsWindowVisible(h) + " " + r.a + "," + r.b + "," + r.c + "," + r.d + " estilo=" + GetWindowLong(h, -16).ToString("x")); return true; }, IntPtr.Zero); } }'; [J]::V([IntPtr]${pai})`).toString().trimEnd());
  } catch { console.log('    sem lista de janelas'); }
};
const evs = []; let ruins = 0; const ok = (n, c, i = '') => { if (!c) ruins++; console.log((c ? 'OK    ' : 'FALHA ') + n + (i !== '' ? ' :: ' + i : '')); };
const ate = async (f, ms = 8000) => { const t = Date.now(); while (Date.now() - t < ms) { const r = await f(); if (r) return r; await sleep(150); } return null; };
if (!process.env.COM_PLACA) app.disableHardwareAcceleration();
process.on('unhandledRejection', e => { console.log('FALHA', e && e.stack || e); app.exit(1); });
app.whenReady().then(async () => {
  fs.mkdirSync(SAIDA, { recursive: true }); fs.mkdirSync(path.join(USER, 'input_config'), { recursive: true });
  // o mesmo que o app escreve antes de cada jogo
  if (!fs.existsSync(path.join(USER, 'config.json'))) fs.writeFileSync(path.join(USER, 'config.json'), JSON.stringify({ General: { console_language: 17, volume_slider: 40, show_splash: false }, Network: { enable_upnp: false }, Input: { background_controller_input: true, use_unified_input_config: true }, GPU: { full_screen: false, fsr_enabled: false } }));
  const BOT = path.join(USER, 'input_config', 'default.ini'), teclas = x => fs.writeFileSync(BOT, `cross = ${x}\noptions = enter\npad_right = right\npad_left = left\naxis_left_x_plus = d\ncross = cross\naxis_left_x = axis_left_x\n`); teclas('k');
  const w = new BrowserWindow({ x: 0, y: 0, width: 1000, height: 640, frame: false }); await w.loadURL('data:text/html,<body style="background:%23707070;color:white;font:20px sans-serif">Barra do app</body>');
  const s = createSession({ onEvent: e => { evs.push(e); if (e.ev !== 'perf' && e.ev !== 'ack') console.log('   ', JSON.stringify(e)); }, onClose: r => console.log('    canal fechou', r) });
  const parent = w.getNativeWindowHandle().readUInt32LE(0); console.log('janela', parent, s.address);
  let jogo = path.join(JOGO, 'eboot.bin');
  if (MODO === 'trancado') { const d = path.join(SAIDA, 'trancado'); fs.mkdirSync(d, { recursive: true }); jogo = path.join(d, 'eboot.bin'); fs.writeFileSync(jogo, crypto.randomBytes(5000)); }
  // como o app faz: sem saída de texto (IGNORA), com saves já na pasta (SAVES) e com prioridade alta (PRIORIDADE)
  if (process.env.SAVES) { const d = path.join(USER, 'home', '1000', 'savedata', 'ADVR00001', 'AUTO'); fs.mkdirSync(d, { recursive: true }); fs.writeFileSync(path.join(d, 'DADOS.BIN'), 'um'); }
  const p = spawn(SHADPS4, ['--ar-ipc', s.address, ...(process.env.SOLTO ? [] : ['--ar-parent', String(parent)]), '--game', jogo],
    { cwd: PASTA, env: { ...process.env, AR_IPC_TOKEN: s.token, SDL_VIDEODRIVER: WIN ? 'windows' : 'x11' }, stdio: process.env.IGNORA ? 'ignore' : ['ignore', fs.openSync(path.join(SAIDA, 'saida.txt'), 'w'), fs.openSync(path.join(SAIDA, 'erros.txt'), 'w')] });
  if (process.env.PRIORIDADE) os.setPriority(p.pid, os.constants.priority.PRIORITY_HIGH);
  let saiu = null; p.on('exit', (c, g) => { saiu = [c, g].join(); console.log('    saiu', saiu); });
  const raw = l => s.raw(l), ack = async l => { const n = evs.length; raw(l); const c = l.split(' ')[0]; const r = await ate(() => evs.slice(n).find(e => (e.ev === 'ack' || e.ev === 'error') && e.cmd === c)); return r ? r.ev + (r.message ? ':' + r.message : '') : 'nada'; };
  const h = await Promise.race([s.ready, sleep(60000).then(() => 'tempo')]); ok('hello', h && h.emu === 'shadps4' && h.proto === 2, JSON.stringify(h));
  if (MODO === 'trancado') {
    ok('jogo trancado: o motivo chega ao app', await ate(() => evs.find(e => e.ev === 'error' && e.cmd === 'aviso' && /trancado/.test(e.message)), 60000)); ok('e o programa fecha', await ate(() => saiu !== null, 20000), saiu);
    if (saiu === null) p.kill('SIGKILL'); console.log(ruins + ' falhas'); app.exit(ruins ? 1 : 0); return;
  }
  // tecla do sistema na janela do jogo, como uma pessoa. segura = quantos ms apertada
  const VK = { Escape: 27, F3: 114, F11: 122, k: 75, q: 81, Return: 13, Right: 39 };
  const tecla = (k, segura = 60) => {
    if (WIN) return ps(`Add-Type -Name U -Namespace M -MemberDefinition '[DllImport("user32.dll")] public static extern void keybd_event(byte v, byte s, uint f, UIntPtr e); [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint c, uint t);'; $s=[byte][M.U]::MapVirtualKey(${VK[k]},0); $e=${k === 'Right' ? 1 : 0}; [M.U]::keybd_event(${VK[k]},$s,$e,[UIntPtr]::Zero); Start-Sleep -Milliseconds ${segura}; [M.U]::keybd_event(${VK[k]},$s,$e+2,[UIntPtr]::Zero)`);
    for (const j of execFileSync('xdotool', ['search', '--pid', String(p.pid)]).toString().trim().split('\n')) { try { execFileSync('xdotool', ['windowfocus', j], { stdio: 'ignore' }); } catch {} }
    execFileSync('xdotool', ['keydown', k, 'sleep', String(segura / 1000), 'keyup', k]);
  };
  const clica = n => (WIN ? ps(`Add-Type -Name U -Namespace M -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y); [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, UIntPtr e);'; [M.U]::SetCursorPos(500,300); ${Array(n).fill('[M.U]::mouse_event(2,0,0,0,[UIntPtr]::Zero); [M.U]::mouse_event(4,0,0,0,[UIntPtr]::Zero);').join(' Start-Sleep -Milliseconds 90; ')}`)
    : execFileSync('xdotool', ['mousemove', '500', '300', 'click', '--repeat', String(n), '--delay', '80', '1']));
  // fundo do jogo: um ponto perto do canto de baixo, longe do quadrado e da barra
  const fundo = (n, x = 60, y = 600) => nomeCor(cor(foto(n), x, y));

  ok('bounds', (await ack('bounds 0 60 1000 580')) === 'ack'); ok('jogo rodando', await ate(() => evs.find(e => e.ev === 'state' && e.state === 'running'), 60000));
  ok('quadros', await ate(() => evs.find(e => e.ev === 'perf' && e.fps > 1), 180000), JSON.stringify(evs.filter(e => e.ev === 'perf').slice(-1)[0])); await ack('show'); await sleep(2000);
  let c = fundo('1-jogo'); ok('imagem do jogo na janela', /^(azul|verde)/.test(c), c); janelas(parent); ok('código do jogo', evs.some(e => e.game === 'ADVR00001'));
  if (MODO === 'captura') {
    const { desktopCapturer, session } = require('electron');
    // outro programa tocando outra nota (1000 Hz): não pode aparecer no som do jogo (436 Hz)
    const wav = path.join(SAIDA, 'outro.wav'), N = 48000 * 40, b = Buffer.alloc(44 + N * 2); b.write('RIFF', 0); b.writeUInt32LE(36 + N * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22); b.writeUInt32LE(48000, 24); b.writeUInt32LE(96000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(N * 2, 40);
    for (let i = 0; i < N; i++) b.writeInt16LE(Math.round(9000 * Math.sin(2 * Math.PI * 1000 * i / 48000)), 44 + i * 2); fs.writeFileSync(wav, b);
    const outro = spawn('powershell', ['-NoProfile', '-Command', `(New-Object Media.SoundPlayer '${wav}').PlaySync()`]);
    const som = async (pid, nome) => { const g = spawn('powershell', ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', path.join(__dirname, 'som.ps1'), String(pid)]), ps = []; let err = '', t1 = 0; const t0 = Date.now(); g.stdout.on('data', d => { t1 = t1 || Date.now(); ps.push(d); }); g.stderr.on('data', d => { err += d; });
      await ate(() => Buffer.concat(ps).length > 48000 * 4 * 3, 30000); g.kill(); const x = Buffer.concat(ps).subarray(-48000 * 4 * 2), n = x.length >> 2, nota = f => { let r = 0, m = 0; for (let i = 0; i < n; i++) { const v = x.readInt16LE(i * 4); r += v * Math.cos(2 * Math.PI * f * i / 48000); m += v * Math.sin(2 * Math.PI * f * i / 48000); } return Math.round(2 * Math.hypot(r, m) / (n || 1)); };
      const r = { nome, bytes: Buffer.concat(ps).length, demorou: t1 - t0, n436: nota(48000 / 110), n1000: nota(1000), err: err.trim().slice(0, 600) }; console.log('    som', JSON.stringify(r)); return r; };
    const a1 = await som(p.pid, 'emulador'); ok('som do jogo', a1.n436 > 100, a1.n436); ok('sem o som de outro programa', a1.bytes > 0 && a1.n1000 < 20, a1.n1000);
    const a2 = await som(outro.pid, 'outro'); ok('o outro programa estava tocando', a2.n1000 > 100, a2.n1000); outro.kill();
    // imagem
    const id = w.getMediaSourceId(), fontes = await desktopCapturer.getSources({ types: ['window'], thumbnailSize: { width: 0, height: 0 } }); console.log('    janela do app', id, 'na lista:', fontes.some(f => f.id === id), fontes.map(f => f.id + ' ' + f.name).join(' | '));
    const html = path.join(SAIDA, 'c.html'); fs.writeFileSync(html, '<body style="background:#707070;color:white">Barra do app</body>'); await w.loadFile(html); await ack('show'); await sleep(1500);
    const pai = w.getNativeWindowHandle().readUInt32LE(0), filhas = [...ps(`Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public class K { public delegate bool F(IntPtr h, IntPtr l); [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr p, F f, IntPtr l); [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint p); public static void V(IntPtr p, uint q) { EnumChildWindows(p, (h, l) => { uint x; GetWindowThreadProcessId(h, out x); if (x == q) Console.WriteLine("filha " + h); return true; }, IntPtr.Zero); } }'; [K]::V([IntPtr]${pai}, ${p.pid})`).toString().matchAll(/filha (\d+)/g)].map(m => m[1]);
    const telas = await desktopCapturer.getSources({ types: ['screen'], thumbnailSize: { width: 0, height: 0 } });
    let alvo = null; session.defaultSession.setDisplayMediaRequestHandler((req, cb) => cb({ video: { id: alvo, name: 'jogo' } }));
    const tenta = async (nome, qual) => { alvo = qual; const r = await Promise.race([sleep(20000).then(() => ({ erro: 'demorou demais' })), w.webContents.executeJavaScript(`(async () => { let s; try { s = await navigator.mediaDevices.getDisplayMedia({ video: { frameRate: 60 }, audio: false }); const v = document.createElement('video'); v.muted = true; v.srcObject = s; await v.play(); await new Promise(r => setTimeout(r, 1500));
      const c = document.createElement('canvas'); c.width = v.videoWidth; c.height = v.videoHeight; const g = c.getContext('2d'); let n = 0; const t = performance.now(); await new Promise(r => { const f = () => { n++; performance.now() - t < 3000 ? v.requestVideoFrameCallback(f) : r(); }; v.requestVideoFrameCallback(f); setTimeout(r, 4000); });
      const soma = []; let cores = {}; for (let i = 0; i < 6; i++) { g.drawImage(v, 0, 0); const d = g.getImageData(0, 0, c.width, c.height).data; let x = 0; cores = {}; for (let k = 0; k < d.length; k += 4 * 37) { x = (x * 31 + d[k] + d[k + 1] * 3 + d[k + 2] * 7) >>> 0; const q = (d[k] >> 5) + ',' + (d[k + 1] >> 5) + ',' + (d[k + 2] >> 5); cores[q] = (cores[q] || 0) + 1; } soma.push(x); await new Promise(r => setTimeout(r, 200)); }
      const tot = Object.values(cores).reduce((a, b) => a + b, 0); return { w: v.videoWidth, h: v.videoHeight, fps: Math.round(n / 3), quadrosDiferentes: new Set(soma).size, cores: Object.entries(cores).sort((a, b) => b[1] - a[1]).slice(0, 4).map(([k, n]) => k + '=' + Math.round(n / tot * 100) + '%'), foto: c.toDataURL('image/jpeg', .8) }; } catch (e) { return { erro: e.name + ' ' + e.message }; } finally { if (s) s.getTracks().forEach(t => t.stop()); } })()`, true)]);
      if (r.foto) { fs.writeFileSync(path.join(SAIDA, 'capturado-' + nome + '.jpg'), Buffer.from(r.foto.split(',')[1], 'base64')); delete r.foto; } console.log('    imagem', nome, qual, JSON.stringify(r)); await sleep(500); return r; };
    await tenta('app-nativa', `window:${pai}:0`);
    // a captura continua quando a janela muda: tela cheia, volta, maximizada
    w.setMenu(null); alvo = `window:${pai}:0`; const pega = async (qual = `window:${pai}:0`) => { alvo = qual; const e = await w.webContents.executeJavaScript(`(async () => { try { if (window.t) window.t.stop(); const s = await navigator.mediaDevices.getDisplayMedia({ video: { frameRate: { ideal: 60 }, cursor: 'never' }, audio: false }); const t = window.t = s.getVideoTracks()[0], r = new MediaStreamTrackProcessor({ track: t, maxBufferSize: 2 }).readable.getReader(); window.q = []; t.onended = () => q.push('fim'); t.onmute = () => q.push('mudo'); t.onunmute = () => q.push('volta'); (async () => { for (;;) { const { value: f, done } = await r.read(); if (done) { q.push('acabou'); break; } q.push(f.displayWidth + 'x' + f.displayHeight); f.close(); } })(); return 'ok'; } catch (e) { return e.name + ' ' + e.message; } })()`, true); console.log('    conta pega', qual, e); }; await pega();
    const conta = async nome => { for (let i = 0; i < 4; i++) { await w.webContents.executeJavaScript('q.length = 0'); await sleep(1500); const l = await w.webContents.executeJavaScript('q'), m = {}; for (const x of l) m[x] = (m[x] || 0) + 1; console.log('    conta', nome, i, JSON.stringify(m), JSON.stringify(w.getContentSize())); } return ate(async () => { await w.webContents.executeJavaScript('q.length = 0'); await sleep(1000); return (await w.webContents.executeJavaScript('q.length')) > 3; }, 5000); };
    ok('captura parada no lugar', await conta('normal'));
    w.setFullScreen(true); await sleep(1500); let [W, H] = w.getContentSize(); await ack(`bounds 0 60 ${W} ${H - 60}`); if (!await conta('cheia')) { await pega(); ok('captura em tela cheia, pegando de novo', await conta('cheia-de-novo')); await pega(telas[0].id); ok('captura da tela inteira', await conta('cheia-tela')); await pega(); }
    await ack(`bounds 0 0 ${W} ${H}`); ok('captura com o jogo na tela toda', await conta('toda')); foto('captura-toda');
    w.setFullScreen(false); await sleep(1500); [W, H] = w.getContentSize(); await ack(`bounds 0 60 ${W} ${H - 60}`); if (!await conta('volta')) { await pega(); ok('captura de volta, pegando de novo', await conta('volta-de-novo')); }
    w.maximize(); await sleep(1500); [W, H] = w.getContentSize(); await ack(`bounds 0 60 ${W} ${H - 60}`); ok('captura maximizada', await conta('maximizada'));
    ok('sai', (await ack('stop')) === 'ack' && await ate(() => saiu !== null, 20000), saiu);
  } else if (MODO === 'teclas') {
    clica(1); await sleep(800);
    for (const [k, f] of [['Escape', e => e.ev === 'escape'], ['F3', e => e.key === 'F3'], ['F11', e => e.key === 'F11']]) { const n = evs.length; tecla(k); ok('tecla ' + k + ' chega ao app', await ate(() => evs.slice(n).find(f), 3000)); }
    // a foto sai com a tecla ainda apertada. O PowerShell roda solto: com a janela do app parada à espera dele, o Windows
    // também segura o teclado da janela do jogo, que é filha dela
    const segurando = async (k, n) => { if (WIN) { const t = spawn('powershell', ['-NoProfile', '-Command', `Add-Type -Name U -Namespace M -MemberDefinition '[DllImport("user32.dll")] public static extern void keybd_event(byte v, byte s, uint f, UIntPtr e); [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint c, uint t);'; $s=[byte][M.U]::MapVirtualKey(${VK[k]},0); [M.U]::keybd_event(${VK[k]},$s,0,[UIntPtr]::Zero); Start-Sleep 9; [M.U]::keybd_event(${VK[k]},$s,2,[UIntPtr]::Zero)`]); await sleep(4000); const r = fundo(n); await new Promise(x => t.on('exit', x)); return r; }
      execFileSync('xdotool', ['keydown', k]); await sleep(1500); const r = fundo(n); execFileSync('xdotool', ['keyup', k]); return r; };
    c = await segurando('k', '2-k'); ok('K é o X do jogo', c.startsWith('vermelho'), c);
    teclas('q'); ok('troca as teclas na hora', (await ack('pads')) === 'ack'); await sleep(500);
    c = await segurando('k', '3-k-trocado'); ok('K não é mais o X', !c.startsWith('vermelho'), c); c = await segurando('q', '4-q'); ok('Q agora é o X', c.startsWith('vermelho'), c);
    await segurando('Return', '5-salvando'); await sleep(1500); c = fundo('5-salvou'); ok('OPTIONS grava o save', /^(verde|amarelo)/.test(c), c);
    const n = evs.length; clica(2); ok('clique duplo vale F11', await ate(() => evs.slice(n).find(e => e.key === 'F11'), 3000));
    ok('sai', (await ack('stop')) === 'ack' && await ate(() => saiu !== null, 20000), saiu);
  } else if (MODO === 'longe') {
    // quem joga de longe: o jogador 1 mexe o quadrado branco; o 2 entra como outro usuário do console (quadrado preto)
    const mede = (n, espera = 900) => sleep(espera).then(() => { const a = foto(n), i = nativeImage.createFromPath(a), L = i.getSize().width, b = i.toBitmap(); const acha = q => { let x = 0, y = 0, k = 0; for (let v = 90; v < 620; v += 3) for (let u = 5; u < 995; u += 3) { const o = (v * L + u) * 4; if (q(b[o + 2], b[o + 1], b[o])) { x += u; y += v; k++; } } return k > 60 ? { x: Math.round(x / k), y: Math.round(y / k) } : null; };
      return { um: acha((r, g, z) => r > 230 && g > 230 && z > 230), dois: acha((r, g, z) => r < 12 && g < 12 && z < 12), x2: acha((r, g, z) => r > 190 && g < 60 && z < 70) }; });
    const a = await mede('longe-0'); ok('começa só com o jogador 1', a.um && !a.dois, JSON.stringify(a));
    raw('input 1 128 128 128 128 128'); await sleep(700); raw('input 1 0 128 128 128 128'); const b = await mede('longe-1'), b2 = await mede('longe-1b'); ok('jogador 1 anda para a direita e para', b.um && b.um.x > a.um.x + 40 && b2.um.x === b.um.x, JSON.stringify([b, b2]));
    raw('input 1 0 128 0 128 128'); await sleep(500); raw('input 1 off'); const c1 = await mede('longe-2'); ok('alavanca do jogador 1 para cima', c1.um && c1.um.y < b.um.y - 30, JSON.stringify(c1));
    raw('input 2 0 128 128 128 128'); const d = await mede('longe-3', 2500); ok('o jogador 2 entra', d.dois && d.um, JSON.stringify(d));
    raw('input 2 1 128 128 128 128'); const e = await mede('longe-4'); ok('o ✕ dele', e.x2, JSON.stringify(e));
    raw('input 2 0 255 255 128 128'); await sleep(600); raw('input 2 0 128 128 128 128'); const f = await mede('longe-5'); ok('ele anda na diagonal, e o jogador 1 não', f.dois && f.dois.x > d.dois.x + 30 && f.dois.y > d.dois.y + 30 && Math.abs(f.um.x - d.um.x) < 3, JSON.stringify(f));
    raw('input 2 off'); const g = await mede('longe-6', 2500); ok('e sai', g.um && !g.dois, JSON.stringify(g));
    for (const l of ['input 5 0 128 128 128 128', 'input 1 70000 128 128 128 128', 'input 1 0 300 0 0 0', 'input 1 0', 'input 2 nada']) { const r = await ack(l); ok('recusa ' + l, r.startsWith('error'), r); }
    ok('sai', (await ack('stop')) === 'ack' && await ate(() => saiu !== null, 20000), saiu);
  } else if (MODO === 'pausado') {
    ok('pausa e esconde', (await ack('pause')) === 'ack' && (await ack('hide')) === 'ack'); await sleep(800);
    ok('sai pausado', (await ack('stop')) === 'ack' && await ate(() => saiu !== null, 20000), saiu);
  } else if (MODO === 'queda') { s.close(); ok('app caiu: o emulador fecha sozinho', await ate(() => saiu !== null, 20000), saiu); }
  else if (saiu === null) {
    for (let i = 0; i < 5; i++) { // várias vezes: parar no meio de qualquer coisa não pode travar
      const n = evs.length; ok('pausa ' + (i + 1), (await ack('pause')) === 'ack' && await ate(() => evs.slice(n).find(e => e.state === 'paused'))); await sleep(300);
      const m = evs.length; ok('continua ' + (i + 1), (await ack('resume')) === 'ack' && await ate(() => evs.slice(m).find(e => e.ev === 'perf' && e.fps > 1), 15000));
    }
    ok('pausa e esconde', (await ack('pause')) === 'ack' && (await ack('hide')) === 'ack'); await sleep(700); c = fundo('2-escondido'); ok('escondido: aparece o app', c.startsWith('outra'), c);
    ok('volta', (await ack('show')) === 'ack' && (await ack('resume')) === 'ack'); await sleep(1500); c = fundo('3-volta'); ok('o jogo voltou', /^(azul|verde)/.test(c), c);
    ok('muda de tamanho', (await ack('bounds 100 100 640 400')) === 'ack'); await sleep(2500); c = fundo('4-tamanho', 130, 465); ok('jogo no lugar novo', /^(azul|verde)/.test(c), c); c = nomeCor(cor(path.join(SAIDA, '4-tamanho.png'), 60, 600)); ok('app em volta', c.startsWith('outra'), c);
    for (const l of ['set volume 30', 'set volume 100', 'set upscaler 1', 'set sharpen 80', 'set sharpen 0', 'set upscaler 0', 'set show_fps 1', 'set show_fps 0', 'set cursor 0', 'set cursor 1', 'ping', 'pads']) { const r = await ack(l); ok(l, r === 'ack', r); }
    for (const l of ['set scale 2', 'set volume 101', 'set nada 1', 'reset', 'xyz', 'bounds a b c d']) { const r = await ack(l); ok('recusa ' + l, r.startsWith('error'), r); }
    const dir = path.join(USER, 'screenshots'), lista = () => { try { return fs.readdirSync(dir, { recursive: true }).map(String).filter(n => /\.(png|jpg)$/i.test(n)); } catch { return []; } };
    ok('captura', (await ack('screenshot')) === 'ack' && await ate(() => lista().length, 15000), lista().join()); await sleep(1500);
    for (const n of lista()) fs.copyFileSync(path.join(dir, n), path.join(SAIDA, 'captura-' + path.basename(n)));
    ok('continua com quadros', await ate(() => evs.slice(-4).find(e => e.ev === 'perf' && e.fps > 1), 9000));
    ok('sai', (await ack('stop')) === 'ack' && await ate(() => saiu !== null, 20000), saiu); ok('despediu-se', evs.some(e => e.ev === 'bye'));
  }
  if (saiu === null) p.kill('SIGKILL'); console.log(ruins + ' falhas'); app.exit(ruins ? 1 : 0);
});
