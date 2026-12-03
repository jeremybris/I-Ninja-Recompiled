# Builds dist\I-Ninja Installer.exe from the release build: the installer program with a zip of the port appended.
# Run by make_installer.cmd, which sets up the compiler. The zip holds what release.bat ships (no game code, no game
# files) plus the launcher that the installer moves to the top folder.
import glob
import os
import shutil
import struct
import subprocess
import sys

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
out = os.path.join(root, 'out', 'build', 'release')
work = os.path.join(root, 'out', 'installer')
stage = os.path.join(work, 'stage')
dist = os.path.join(root, 'dist')
here = os.path.dirname(os.path.abspath(__file__))


def run(*command, cwd=None):
    print(' '.join(command))
    subprocess.check_call(command, cwd=cwd)


shutil.rmtree(work, ignore_errors=True)
os.makedirs(os.path.join(stage, 'assets'))
os.makedirs(os.path.join(stage, '_top'))
os.makedirs(dist, exist_ok=True)

# the two programs, with the C runtime inside them
for name in ('installer', 'launcher'):
    run('cl', '/nologo', '/std:c++20', '/O1', '/MT', '/EHsc', '/DUNICODE', '/D_UNICODE', os.path.join(here, name + '.cpp'),
        '/Fe:' + os.path.join(work, name + '.exe'), '/Fo:' + os.path.join(work, name + '.obj'),
        '/link', '/subsystem:windows', 'user32.lib', 'gdi32.lib', 'comdlg32.lib', 'shell32.lib')

# the Visual C++ runtime the port and its recompiler need beside them
redist = sorted(glob.glob(os.path.join(os.environ['VCINSTALLDIR'], 'Redist', 'MSVC', '1*', 'x64', 'Microsoft.VC*.CRT')))
if not redist:
    sys.exit('Visual C++ runtime not found under ' + os.environ['VCINSTALLDIR'])
runtime = redist[-1]

for name in ('ININJA.exe', 'dxcompiler.dll', 'dxil.dll'):
    shutil.copy2(os.path.join(out, name), stage)
for name in ('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'):
    shutil.copy2(os.path.join(runtime, name), stage)
shutil.copytree(os.path.join(out, 'compiler'), os.path.join(stage, 'compiler'),
                ignore=lambda folder, names: ['work'] if os.path.samefile(folder, os.path.join(out, 'compiler')) else [])
for name in ('msvcp140.dll', 'vcruntime140.dll'):
    shutil.copy2(os.path.join(runtime, name), os.path.join(stage, 'compiler'))
sdk = open(os.path.join(out, 'sdk_dir.txt')).read().strip()
shutil.copy2(os.path.join(sdk, 'THIRD_PARTY.txt'), stage)
shutil.copy2(os.path.join(here, 'Read Me.txt'), stage)
with open(os.path.join(stage, 'assets', 'put the disc image here.txt'), 'w') as f:
    f.write('The installer puts your I-Ninja (USA) disc image (.iso) in this folder.\n')
shutil.copy2(os.path.join(work, 'launcher.exe'), os.path.join(stage, '_top', 'ININJA.exe'))

payload = os.path.join(work, 'payload.zip')
run(os.path.join(os.environ['SystemRoot'], 'System32', 'tar.exe'), '-a', '-cf', payload, '-C', stage, '.')

target = os.path.join(dist, 'I-Ninja Installer.exe')
with open(target, 'wb') as f:
    f.write(open(os.path.join(work, 'installer.exe'), 'rb').read())
    data = open(payload, 'rb').read()
    f.write(data)
    f.write(b'INJPAYLD' + struct.pack('<Q', len(data)))
print('%s: %.1f MB' % (target, os.path.getsize(target) / 1e6))
