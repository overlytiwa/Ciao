"""Stage Ciao and its complete corresponding source. Python standard library only."""
from pathlib import Path
import sys,shutil,subprocess,zipfile,re,json,hashlib,os
from source_files import source_files
root,work,msys,dist=map(Path,sys.argv[1:])
stage=work/'stage';stage.mkdir(exist_ok=True)
exe=work/'build/Ciao.exe'
shutil.copy2(exe,stage/'Ciao.exe')
subprocess.run([str(msys/'clang64/bin/llvm-strip.exe'),'--strip-all',str(stage/'Ciao.exe')],check=True)
objdump=subprocess.check_output([str(msys/'clang64/bin/llvm-objdump.exe'),'-p',str(stage/'Ciao.exe')],text=True)
imports=re.findall(r'DLL Name:\s*(\S+)',objdump)
system={'advapi32.dll','avrt.dll','bcrypt.dll','cfgmgr32.dll','comctl32.dll','crypt32.dll','d2d1.dll',
        'd3d11.dll','dbghelp.dll','dwrite.dll','dwmapi.dll','dxgi.dll','gdi32.dll','imm32.dll','iphlpapi.dll',
        'kernel32.dll','msvcrt.dll','ntdll.dll','ole32.dll','oleaut32.dll','powrprof.dll','rpcrt4.dll',
        'secur32.dll','setupapi.dll','shcore.dll','shell32.dll','shlwapi.dll','ucrtbase.dll',
        'ncrypt.dll','dnsapi.dll','winhttp.dll','user32.dll','userenv.dll','version.dll','windowscodecs.dll','winmm.dll','ws2_32.dll'}
unknown=[i for i in imports if i.lower() not in system and not i.lower().startswith(('api-ms-win-','ext-ms-win-'))]
if unknown:raise SystemExit(f'Unexpected runtime dependency: {unknown}')
shutil.copy2(stage/'Ciao.exe',dist/'Ciao.exe')
shutil.copy2(work/'CiaoNowPlaying.exe',stage/'CiaoNowPlaying.exe')
shutil.copy2(stage/'CiaoNowPlaying.exe',dist/'CiaoNowPlaying.exe')
for name in ['direct_connection.ps1','direct_connection.cs','wifi_qr_code.cs','now_playing.ps1','now_playing.cs']:
    shutil.copy2(root/'ciao'/name,stage/name)
    shutil.copy2(root/'ciao'/name,dist/name)
shutil.copy2(root/'ciao/assets/Ciao.ico',stage/'Ciao.ico')
for name in ['README.txt','GUIDE.txt','WIFI-CONTROL.txt','HDR-TEST.txt','VERIFICATION.txt','PHONE-FRAMES.txt','THIRD-PARTY-NOTICES.txt']:shutil.copy2(root/'ciao'/name,stage/name)
licenses=stage/'licenses';licenses.mkdir(exist_ok=True)
license_files={
 'uxplay_gpl-3.0.txt':root/'LICENSE',
 'mirrordock_native_mit.txt':root/'win_native/LICENSE',
 'ffmpeg_lgpl-2.1.txt':work/'deps-src/ffmpeg/COPYING.LGPLv2.1',
 'zlib.txt':work/'deps-src/zlib/LICENSE',
 'openssl_apache-2.0.txt':work/'deps-src/openssl/LICENSE.txt',
 'libplist_lgpl-2.1.txt':work/'deps-src/libplist/COPYING.LESSER',
 'llhttp_mit.txt':root/'lib/llhttp/LICENSE-MIT',
 'playfair.txt':root/'lib/playfair/LICENSE.md',
 'winpthreads_mit.txt':msys/'clang64/share/licenses/winpthreads/COPYING',
 'llvm_libcxx_apache-2.0-with-llvm-exception.txt':msys/'clang64/share/licenses/libc++/LICENSE',
}
for name,source in license_files.items():shutil.copy2(source,licenses/name)
shutil.copy2(root/'ciao/LICENSE-CIAO-ASSETS.txt',licenses/'ciao_assets_cc-by-nc-4.0.txt')
scope=(root/'LICENSES.md').read_text(encoding='utf-8-sig')
(stage/'LICENSES.txt').write_text(scope+'\n\nAPPLICATION CODE - GPL\n\n'+(root/'LICENSE').read_text(encoding='utf-8-sig')+'\n\nORIGINAL CIAO ARTWORK / USER DOCS - CC BY-NC 4.0\n\n'+(root/'ciao/LICENSE-CIAO-ASSETS.txt').read_text(encoding='utf-8-sig'),encoding='utf-8')
for component in ['crt','compiler-rt','libunwind']:
    shutil.copytree(msys/'clang64/share/licenses'/component,licenses/component,dirs_exist_ok=True)
# Include the actual package list for this build, along with source archive locks.
if (work/'toolchain-packages.txt').exists():shutil.copy2(work/'toolchain-packages.txt',root/'ciao/toolchain-packages.txt')
with zipfile.ZipFile(dist/'Ciao-source.zip','w',zipfile.ZIP_DEFLATED,compresslevel=6) as z:
    for path,relative in source_files(root,exclude_roots=[work]):z.write(path,Path('Ciao')/relative)
shutil.copy2(dist/'Ciao-source.zip',stage/'Ciao-source.zip')
(dist/'runtime-imports.json').write_text(json.dumps({'architecture':'x86_64','imports':imports,'non_system_dependencies':unknown},indent=2))
for name in ['Ciao.exe','Ciao-source.zip']:
    path=dist/name;print(name,path.stat().st_size,hashlib.sha256(path.read_bytes()).hexdigest())
