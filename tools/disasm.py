# Developer tool (read-only, D-005 of the Harry Potter project; here D-011):
# disassemble a few hundred bytes of the RUNNING game's code and print the
# instructions. Nothing from the image is written to disk.
#   python tools/disasm.py <rva-hex> [length<=4096] [--back N]
import ctypes, ctypes.wintypes as w, sys, subprocess
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

rva = int(sys.argv[1], 16)
length = int(sys.argv[2]) if len(sys.argv) > 2 and not sys.argv[2].startswith('--') else 256
back = int(sys.argv[sys.argv.index('--back') + 1]) if '--back' in sys.argv else 0
if length > 4096: sys.exit('refusing more than 4096 bytes')
out = subprocess.check_output(['powershell', '-NoProfile', '-Command',
    '$p=Get-Process LEGOHobbit; "$($p.Id) $($p.MainModule.BaseAddress)"']).split()
pid, base = int(out[0]), int(out[1])
k = ctypes.WinDLL('kernel32', use_last_error=True)
k.OpenProcess.restype = w.HANDLE
h = k.OpenProcess(0x0410, False, pid)
addr = base + rva - back
buf = ctypes.create_string_buffer(length + back)
got = ctypes.c_size_t()
k.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, length + back, ctypes.byref(got))
k.CloseHandle(h)
md = Cs(CS_ARCH_X86, CS_MODE_32)
for i in md.disasm(buf.raw[:got.value], addr):
    t = i.op_str
    # show call/jump targets and absolute data addresses as exe+RVA
    import re
    t = re.sub(r'0x([0-9a-f]{6,8})', lambda m: ('exe+0x%X' % (int(m.group(1), 16) - base)) if base <= int(m.group(1), 16) < base + 0x2000000 else m.group(0), t)
    print('exe+%06X  %-8s %s' % (i.address - base, i.mnemonic, t))
