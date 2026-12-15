# SPDX-License-Identifier: GPL-2.0-or-later
"""CI-only audit of x64 PE import dependencies. Never consult the runner DLL path."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

# In-box libraries used by this Windows 10/11 x64 target. Never classify a DLL
# as a system dependency merely because Visual Studio put it in System32.
WINDOWS_DLLS = set("""
advapi32.dll bcrypt.dll comctl32.dll d3d11.dll d3dcompiler_47.dll dinput8.dll
dxgi.dll gdi32.dll kernel32.dll kernelbase.dll ole32.dll oleaut32.dll opengl32.dll
shcore.dll shell32.dll shlwapi.dll user32.dll winmm.dll ws2_32.dll wsock32.dll
""".split())
SDK_COMPONENTS = {
    'daytonavrrenderer.dll', 'openxr_loader.dll', 'daytonacameracheck.exe',
    'daytonadrivecheck.exe', 'daytonawheelcalibrate.exe', 'daytonaplay.exe',
}

def imports_from_dump(output):
    if not re.search(r'^.*file format pei-x86-64\s*$', output, re.MULTILINE):
        raise ValueError('not a Windows x64 PE image')
    # GNU objdump does not consistently enumerate delay-load names. No shipped
    # PE currently uses them. Fail closed if that changes, rather than claiming
    # closure for an uninspected table.
    delay = re.findall(r'^\s*Entry\s+d\s+([0-9a-f]+)\s+([0-9a-f]+)\s+Delay Import Directory\s*$',
                       output, re.MULTILINE | re.IGNORECASE)
    if len(delay) != 1 or any(int(value, 16) for value in delay[0]):
        raise ValueError('unknown or nonempty delay-load import table')
    names = re.findall(r'^\s*DLL Name:\s*([^\r\n]+?)\s*$', output, re.MULTILINE)
    if not names or any(not re.fullmatch(r'[A-Za-z0-9_+.\-]+\.dll', n, re.IGNORECASE) for n in names):
        raise ValueError('missing or invalid DLL import name')
    return {n.lower() for n in names}

def unresolved(imports, staged):
    return {n for n in imports if n not in staged and n not in WINDOWS_DLLS and
            not re.fullmatch(r'api-ms-win-(?:core|crt)-[a-z0-9-]+-l[0-9]+-[0-9]+-[0-9]+\.dll', n)}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('directory', type=Path)
    p.add_argument('--renderer-preflight', action='store_true',
                   help='check only renderer, shared OpenXR loader and the three packaged helpers')
    p.add_argument('--objdump', default='objdump')
    args = p.parse_args()
    files = {f.name.lower(): f for f in args.directory.iterdir()
             if f.is_file() and f.suffix.lower() in ('.exe', '.dll')}
    expected = SDK_COMPONENTS if args.renderer_preflight else SDK_COMPONENTS | {'daytonavr.exe'}
    if missing := expected - files.keys():
        print('Missing required package components: ' + ', '.join(sorted(missing)), file=sys.stderr)
        return 1
    if args.renderer_preflight:
        files = {n: files[n] for n in expected}
    errors = []
    for name, path in sorted(files.items()):
        try:
            result = subprocess.run([args.objdump, '-p', str(path)], stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, encoding='ascii', errors='replace',
                                    env={**os.environ, 'LC_ALL':'C'}, check=True)
            imports = imports_from_dump(result.stdout)
            missing = unresolved(imports, files.keys())
            if missing:
                errors.append(name + ': unstaged DLL imports: ' + ', '.join(sorted(missing)))
        except (OSError, ValueError, subprocess.SubprocessError) as err:
            errors.append(name + ': ' + str(err))
    if errors:
        print('\n'.join(errors), file=sys.stderr)
        return 1
    print(f'Daytona x64 static PE imports resolved for {len(files)} packaged components. '
          'Runtime discovery, drivers and hardware remain untested.')
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
