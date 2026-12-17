# keeps Windows awake while the command in argv runs
import ctypes, subprocess, sys
assert ctypes.windll.kernel32.SetThreadExecutionState(0x80000001)
sys.exit(subprocess.call([sys.executable, *sys.argv[1:]]))
