# Builds the two downloads of a release from the release build, into dist:
#   I-Ninja-Recompiled-v<version>-Windows-x64.zip   the port's folder as it is, with recomplauncher.json at its top
#                                                   (what RecompLauncher installs; also for unzip and play)
#   I-Ninja Installer.exe                           the installer program with that folder appended as a zip
# Run by make_installer.cmd, which sets up the compiler. Neither holds game code or game files.
VERSION = '1.4.2'
import glob
import os
import shutil
import struct
import subprocess
import sys
import zipfile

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
for name in ('msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'):
    shutil.copy2(os.path.join(runtime, name), os.path.join(stage, 'compiler'))
sdk = open(os.path.join(out, 'sdk_dir.txt')).read().strip()
shutil.copy2(os.path.join(sdk, 'THIRD_PARTY.txt'), stage)
shutil.copy2(os.path.join(here, 'Read Me.txt'), stage)
with open(os.path.join(stage, 'assets', 'put the disc image here.txt'), 'w') as f:
    f.write('The installer puts your I-Ninja (USA) disc image (.iso) in this folder.\n')
# what RecompLauncher reads to set the game up, start it and show its settings: at the top, beside the program
shutil.copy2(os.path.join(root, 'recomplauncher.json'), stage)

tar = os.path.join(os.environ['SystemRoot'], 'System32', 'tar.exe')
portable = os.path.join(dist, 'I-Ninja-Recompiled-v%s-Windows-x64.zip' % VERSION)
if os.path.exists(portable):
    os.remove(portable)
# written here, not by tar, so the names in it have no ./ in front and recomplauncher.json is plainly at the top
with zipfile.ZipFile(portable, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as z:
    for folder, _, names in os.walk(stage):
        for name in sorted(names):
            path = os.path.join(folder, name)
            z.write(path, os.path.relpath(path, stage).replace(os.sep, '/'))
print('%s: %.1f MB' % (portable, os.path.getsize(portable) / 1e6))

# the installer's copy has the launcher it puts beside itself as well
os.makedirs(os.path.join(stage, '_top'))
shutil.copy2(os.path.join(work, 'launcher.exe'), os.path.join(stage, '_top', 'ININJA.exe'))
payload = os.path.join(work, 'payload.zip')
run(tar, '-a', '-cf', payload, '-C', stage, '.')

target = os.path.join(dist, 'I-Ninja Installer.exe')
with open(target, 'wb') as f:
    f.write(open(os.path.join(work, 'installer.exe'), 'rb').read())
    data = open(payload, 'rb').read()
    f.write(data)
    f.write(b'INJPAYLD' + struct.pack('<Q', len(data)))
print('%s: %.1f MB' % (target, os.path.getsize(target) / 1e6))
