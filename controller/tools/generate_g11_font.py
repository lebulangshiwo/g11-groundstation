"""Subset the OFL Noto Sans SC package; no Windows system font dependency."""
from pathlib import Path
import json
import re
import shutil
import subprocess
from fontTools.ttLib import TTFont

root = Path(__file__).resolve().parents[1]
tools = root.parents[1] / '工具/lvgl-font/node_modules'
package = tools / '@fontsource/noto-sans-sc'
source = root / 'lvgl/src'
characters = set(chr(c) for c in range(32, 127))
for path in source.glob('*.c'):
    if path.name == 'gcs_font_32.c':
        continue
    content = path.read_text(encoding='utf-8')
    for literal in re.findall(r'"(?:[^"\\]|\\.)*"', content):
        try:
            characters.update(c for c in json.loads(literal) if ord(c) >= 32)
        except ValueError:
            pass
remaining = set(characters)
command = ['node', str(tools / 'lv_font_conv/lv_font_conv.js'), '--size', '32', '--bpp', '2',
    '--format', 'lvgl', '--no-kerning', '--lv-font-name', 'gcs_font_32', '-o', str(source / 'gcs_font_32.c')]
css = (package / '400.css').read_text(encoding='utf-8')
for block in re.findall(r'@font-face\s*\{(.*?)\}', css, re.S):
    font = re.search(r'url\(\./([^)]*\.woff)\)', block)
    ranges = re.search(r'unicode-range:\s*([^;]+)', block)
    if not font or not ranges:
        continue
    intervals = []
    for span in ranges[1].split(','):
        low, _, high = span.strip()[2:].partition('-')
        intervals.append((int(low, 16), int(high or low, 16)))
    selected = {c for c in remaining if any(a <= ord(c) <= b for a, b in intervals)}
    if selected:
        unpacked = tools.parents[1] / 'lvgl-font-source' / (Path(font[1]).stem + '.ttf')
        unpacked.parent.mkdir(parents=True, exist_ok=True)
        face = TTFont(package / font[1])
        face.flavor = None
        face.save(unpacked)
        command.extend(['--font', str(unpacked), '--symbols', ''.join(sorted(selected))])
        remaining -= selected
if remaining:
    raise RuntimeError(f'Missing glyphs: {sorted(remaining)}')
subprocess.run(command, check=True)
shutil.copy2(package / 'LICENSE', source / 'NotoSansSC-OFL.txt')
(root / 'lvgl/font-source.json').write_text(json.dumps({'package':'@fontsource/noto-sans-sc', 'version':'5.3.2',
    'converter':'lv_font_conv@1.5.3', 'size_px':32, 'bpp':2, 'glyphs':len(characters),
    'characters': ''.join(sorted(characters)), 'missing_glyphs':[]}, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
print(json.dumps({'glyphs':len(characters), 'font_c_bytes':(source/'gcs_font_32.c').stat().st_size}))
