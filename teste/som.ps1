# Grava só o som de um programa (e dos filhos dele): 48 kHz, 2 lados, 16 bits, na saída padrão. Uso: som.ps1 <pid>
param([int]$Alvo)
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using System.Threading;
public static class Som {
  [StructLayout(LayoutKind.Sequential)] struct Params { public int Tipo; public uint Pid; public int Modo; }
  [StructLayout(LayoutKind.Sequential)] struct Blob { public ushort vt, r1, r2, r3; public int cb; public IntPtr dados; }
  [StructLayout(LayoutKind.Sequential, Pack = 2)] struct Formato { public ushort tag, canais; public uint taxa, bytesSeg; public ushort bloco, bits, extra; }
  [ComImport, Guid("72A22D78-CDE4-431D-B8CC-843A71199B6D"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IOperacao { void GetActivateResult([MarshalAs(UnmanagedType.Error)] out int hr, [MarshalAs(UnmanagedType.IUnknown)] out object o); }
  [ComImport, Guid("41D949AB-9862-444A-80F6-C261334DA5EB"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface IPronto { void ActivateCompleted(IOperacao op); }
  [ComImport, Guid("94EA2B94-E9CC-49E0-C0FF-EE64CA8F5B90"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface IAgil { }
  [ComImport, Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface ICliente {
    void Initialize(int modo, uint flags, long buffer, long periodo, ref Formato f, IntPtr sessao);
    void GetBufferSize(out uint n); void GetStreamLatency(out long l); void GetCurrentPadding(out uint n);
    [PreserveSig] int IsFormatSupported(int m, ref Formato f, IntPtr perto); void GetMixFormat(out IntPtr f); void GetDevicePeriod(out long a, out long b);
    void Start(); void Stop(); void Reset(); void SetEventHandle(IntPtr h); void GetService(ref Guid id, [MarshalAs(UnmanagedType.IUnknown)] out object o);
  }
  [ComImport, Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
  interface ICaptura { [PreserveSig] int GetBuffer(out IntPtr d, out uint n, out uint flags, out ulong pos, out ulong t); void ReleaseBuffer(uint n); void GetNextPacketSize(out uint n); }
  class Pronto : IPronto, IAgil { public ManualResetEvent ok = new ManualResetEvent(false); public void ActivateCompleted(IOperacao op) { ok.Set(); } }
  [DllImport("Mmdevapi.dll", ExactSpelling = true, PreserveSig = false)]
  static extern void ActivateAudioInterfaceAsync([MarshalAs(UnmanagedType.LPWStr)] string id, ref Guid iid, IntPtr p, IPronto h, out IOperacao op);
  public static void Grava(uint pid) {
    var p = new Params { Tipo = 1, Pid = pid, Modo = 0 }; var pp = Marshal.AllocHGlobal(Marshal.SizeOf(p)); Marshal.StructureToPtr(p, pp, false);
    var b = new Blob { vt = 65, cb = Marshal.SizeOf(p), dados = pp }; var pb = Marshal.AllocHGlobal(Marshal.SizeOf(b)); Marshal.StructureToPtr(b, pb, false);
    var iid = typeof(ICliente).GUID; var h = new Pronto(); IOperacao op;
    ActivateAudioInterfaceAsync("VAD\\Process_Loopback", ref iid, pb, h, out op);
    if (!h.ok.WaitOne(5000)) throw new Exception("sem resposta");
    int hr; object o; op.GetActivateResult(out hr, out o); Marshal.ThrowExceptionForHR(hr); var c = (ICliente)o;
    var f = new Formato { tag = 1, canais = 2, taxa = 48000, bits = 16, bloco = 4, bytesSeg = 192000 };
    c.Initialize(0, 0x00020000 | 0x00040000 | 0x80000000, 200000, 0, ref f, IntPtr.Zero);
    var ev = new AutoResetEvent(false); c.SetEventHandle(ev.SafeWaitHandle.DangerousGetHandle());
    var ic = typeof(ICaptura).GUID; object s; c.GetService(ref ic, out s); var cap = (ICaptura)s; c.Start();
    var saida = Console.OpenStandardOutput(); var buf = new byte[0]; Console.Error.WriteLine("gravando");
    while (true) {
      ev.WaitOne(1000); uint n; cap.GetNextPacketSize(out n);
      while (n > 0) { IntPtr d; uint q, fl; ulong a, t; if (cap.GetBuffer(out d, out q, out fl, out a, out t) != 0) break;
        int len = (int)q * 4; if (buf.Length < len) buf = new byte[len]; if ((fl & 2) != 0) Array.Clear(buf, 0, len); else Marshal.Copy(d, buf, 0, len);
        cap.ReleaseBuffer(q); saida.Write(buf, 0, len); saida.Flush(); cap.GetNextPacketSize(out n); }
    }
  }
}
'@
try { [Som]::Grava([uint32]$Alvo) } catch { [Console]::Error.WriteLine('ERRO ' + $_.Exception.ToString()); exit 1 }
