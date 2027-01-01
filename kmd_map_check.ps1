# Read-only: how much kernel memory vc7km holds. Its page table map has 8192 entries of 4 KB. When
# it is full (about 36 MB in all), new programs cannot submit GPU work until Windows is restarted.
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
public static class AprPool { [DllImport("ntdll.dll")] static extern int NtQuerySystemInformation(int c, IntPtr b, int n, out int r);
public static long Bytes(string tag) { int n = 1 << 20, r, st; IntPtr b; while (true) { b = Marshal.AllocHGlobal(n); st = NtQuerySystemInformation(22, b, n, out r);
 if ((uint)st != 0xC0000004) break; Marshal.FreeHGlobal(b); n *= 2; }
 try { if (st != 0) return -1; int count = Marshal.ReadInt32(b); for (int i = 0; i < count; i++) { IntPtr p = b + 8 + i * 40; var t = new byte[4]; Marshal.Copy(p, t, 0, 4);
 if (System.Text.Encoding.ASCII.GetString(t) == tag) return Marshal.ReadInt64(p, 32); } return 0; } finally { Marshal.FreeHGlobal(b); } } }
"@
"vc7km holds {0:N1} MB (full at about 36 MB)" -f ([AprPool]::Bytes('RVc7') / 1MB)
