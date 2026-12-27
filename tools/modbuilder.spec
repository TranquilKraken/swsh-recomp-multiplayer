# PyInstaller spec: the maker of the mods that come with the port (tools/swsh/included_mods) as a standalone onedir
# helper, so the start screen can make them on the player's machine without Python (runtime/includedmods.c).
# `make mod-helper` -> build/helper/modbuilder/ (modbuilder[.exe] + _internal/). Same command line as build.py.
# It needs nothing but Python's standard library, so most of what PyInstaller would pack is left out.
import os
import sys

SCRIPTS = os.path.join(os.path.normpath(SPECPATH), 'swsh', 'included_mods')

a = Analysis(
    [os.path.join(SCRIPTS, 'build.py')],
    pathex=[SCRIPTS],
    binaries=[],
    datas=[],
    hiddenimports=[],
    excludes=['tkinter', 'pydoc', 'doctest', 'unittest', 'pdb', 'numpy', 'setuptools', '_distutils_hack', 'pkg_resources',
              'capstone', 'unicorn', 'lz4', 'ssl', '_ssl', '_hashlib', '_multibytecodec', '_codecs_cn', '_codecs_hk',
              '_codecs_iso2022', '_codecs_jp', '_codecs_kr', '_codecs_tw', '_decimal', '_lzma', '_bz2', '_socket'],
    noarchive=False,
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz,
    a.scripts,
    exclude_binaries=True,
    name='modbuilder',
    console=True,  # (its output goes to a log file; no window: CREATE_NO_WINDOW)
    strip=sys.platform == 'darwin',
    upx=False,
)
coll = COLLECT(exe, a.binaries, a.datas, strip=sys.platform == 'darwin', upx=False, name='modbuilder')
