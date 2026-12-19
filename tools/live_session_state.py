# SPDX-License-Identifier: GPL-3.0-or-later
# Prints the watched match session's stop record, pause flags and waiting shouts. Read-only; Steam build.
# Usage: python tools/live_session_state.py [match address ...]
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

import time
def q(a): return struct.unpack('<Q',rd(a,8))[0]
def i32(a): return struct.unpack('<i',rd(a,4))[0]
try: mgr=q(0x146374480); ses=q(q(mgr+8)); cl=q(q(ses+40))
except struct.error: sys.exit('no watched match is in progress')
for r in range(3):
    b=rd(cl+192,28); sm=q(ses+64)
    print(time.strftime('%X'),'stop',i32(cl+192),'runUntil',i32(cl+196),'kind',b[8],'fresh',b[10],'paused',b[16],b[20],'applyFlag',i32(cl+216),'session match',hex(sm),'clock',i32(sm+2536))
    s0,e0=q(ses+256),q(ses+264)
    for p in range(s0,e0,8):
        c=rd(q(p),56); clk=struct.unpack_from('<i',c,44)[0]; print('  waiting: type',c[13],'side',c[14],'code',struct.unpack_from('<i',c,40)[0],'for tick',-1000000-clk)
    print('  viewer list',(q(cl+232)-q(cl+224))//8)
    time.sleep(1)
for x in sys.argv[1:]: print(x,'clock',i32(int(x,16)+2536))
