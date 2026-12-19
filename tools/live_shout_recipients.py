# SPDX-License-Identifier: GPL-3.0-or-later
# Compares each shout's recipients with the home side's players on the pitch. Read-only; Steam build.
# Home side only: for an away match read MatchTeamHome + 8.
# Reads the offsets from fm24-trainer, cloned beside this repo.
# Usage: python tools/live_shout_recipients.py <match address> ...
import ctypes as C, pathlib, struct, subprocess, sys
from ctypes import wintypes as W
k=C.WinDLL('kernel32',use_last_error=True)
out=subprocess.run(['tasklist','/FI','IMAGENAME eq fm.exe','/FO','CSV','/NH'],capture_output=True,text=True).stdout
pid=int(out.split('","')[1])
k.OpenProcess.restype=W.HANDLE
h=k.OpenProcess(0x0410,False,pid)
class M(C.Structure): _fields_=[('b',C.c_uint64),('ab',C.c_uint64),('ap',W.DWORD),('p',W.WORD),('s',C.c_uint64),('st',W.DWORD),('pr',W.DWORD),('t',W.DWORD)]
k.VirtualQueryEx.argtypes=[W.HANDLE,C.c_uint64,C.c_void_p,C.c_size_t]
k.ReadProcessMemory.argtypes=[W.HANDLE,C.c_uint64,C.c_void_p,C.c_size_t,C.c_void_p]
def rd(a,n):
    b=C.create_string_buffer(n); g=C.c_size_t()
    return b.raw[:g.value] if k.ReadProcessMemory(h,a,b,n,C.byref(g)) else b''

def q(a): return struct.unpack('<Q',rd(a,8))[0]
def i32(a): return struct.unpack('<i',rd(a,4))[0]
import re
en=(pathlib.Path(__file__).resolve().parents[2]/'fm24-trainer/src/enums/game.h').read_text(encoding='utf-8')
E=lambda n:int(re.search(r'\b'+n+r' = (\w+)',en).group(1),0)
for x in sys.argv[1:]:
    m=int(x,16); team=q(m+E('MatchTeamHome')); n=rd(team+E('TeamListedPlayers'),1)[0]
    on=set()
    for j in range(min(n,40)):
        p=q(team+E('TeamPlayers')+8*j)
        if p and rd(p+E('PlayerOnPitch'),1)[0]==1: on.add(i32(p+E('PlayerUid')))
    print(x,'clock',i32(m+2536),'on pitch',len(on))
    s0,e0=q(m+1872),q(m+1880)
    for a in range(s0,e0,8):
        c=q(a); b=rd(c,56)
        if b[13]!=17: continue
        t=struct.unpack_from('<i',b,8)[0]; u=[struct.unpack('<ii',rd(q(z),8)) for z in range(*struct.unpack_from('<QQ',b,16),8)]
        ids={v[0] for v in u if v[0]!=-1}
        print('  shout tick',t,'minute',b[12],'code/clock/min',struct.unpack_from('<iii',b,40),'entries',len(ids),'not on pitch now',sorted(ids-on),'on pitch but missed',sorted(on-ids))
