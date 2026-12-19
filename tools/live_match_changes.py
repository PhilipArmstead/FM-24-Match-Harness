# SPDX-License-Identifier: GPL-3.0-or-later
# Lists every GAME_MATCH in fm.exe with its clock and recorded changes. Read-only; Steam build.
# Usage: python tools/live_match_changes.py [match address ...]  (no address: scan, about 20 s)
import ctypes as C, struct, subprocess, sys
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
pat=struct.pack('<Q',0x1456083C8); a=0; m=M(); found=[]
if len(sys.argv)>1: found=[int(x,16) for x in sys.argv[1:]]
while len(sys.argv)<2 and k.VirtualQueryEx(h,a,C.byref(m),C.sizeof(m)):
    if m.st==0x1000 and m.t==0x20000 and m.pr&0xff in(4,0x40):
        for o in range(0,m.s,1<<24):
            d=rd(m.b+o,min(1<<24,m.s-o)); i=d.find(pat)
            while i>=0:
                if (m.b+o+i)%8==0: found.append(m.b+o+i)
                i=d.find(pat,i+1)
    a=m.b+m.s
names={1:'?1',4:'substitution',5:'roles',6:'taken off',18:'taken off',7:'team talk',8:'tactic name',9:'human flags',10:'opp instr',12:'send off',13:'tactic creator',15:'asst talk flag',16:'asst opp flag',17:'shout',19:'set pieces',22:'put on',23:'fate'}
for x in found:
    v=rd(x+1872,16)
    if len(v)<16: continue
    s,e=struct.unpack('<QQ',v)
    n=(e-s)//8 if e>=s else -1
    clk=struct.unpack('<i',rd(x+2536,4) or b'\0'*4)[0]
    print(hex(x),'clock',clk,'changes',n)
    if 0<n<200:
        L=[]
        for p in struct.unpack('<%dQ'%n,rd(s,8*n)):
            c=rd(p,56)
            if len(c)<56: continue
            t=struct.unpack_from('<i',c,8)[0]; ty=c[13]; sd=struct.unpack_from('b',c,14)[0]
            code=struct.unpack_from('<i',c,40)[0] if ty==17 else ''
            L.append((t,sd,names.get(ty,ty),code,c[16:40].hex() if ty in(4,6,18,22,9) else ''))
        for r in sorted(L,key=lambda r:r[0]): print('  %6d %3d:%02d side %d %s %s %s'%(r[0],r[0]//240,r[0]//4%60,*r[1:]))
