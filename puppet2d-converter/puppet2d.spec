# -*- mode: python ; coding: utf-8 -*-


a = Analysis(
    ['C:/msys64/tmp/tmpk1r436co_entry.py'],
    pathex=['D:/Share/htdocs/llm/puppet2d-converter/src'],
    binaries=[],
    datas=[],
    hiddenimports=['puppet2d.cli', 'PIL', 'puppet2d.codecs.live2d.cubism', 'puppet2d.codecs.live2d.inochi', 'puppet2d.codecs.live2d.ayagami', 'puppet2d.codecs.live2d.ayatsuri', 'puppet2d.codecs.spine.spine_json', 'puppet2d.codecs.spine.dragonbones', 'puppet2d.codecs.spine.spriter', 'puppet2d.codecs.spine.creature2d', 'puppet2d.codecs.spine.coatools', 'puppet2d.codecs.spine.godot'],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name='puppet2d',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    upx_exclude=[],
    runtime_tmpdir=None,
    console=True,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
)
