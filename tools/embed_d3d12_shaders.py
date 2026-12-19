"""Embed DXC build products; the direct backend needs no runtime shader compiler."""
from pathlib import Path
import sys
output = Path(sys.argv[1])
entries = []
names = set()
for filename in sys.argv[2:]:
    path = Path(filename)
    if path.suffix != '.cso' or not path.stem.startswith('d3d12_'):
        raise ValueError(f'Unrecognized DXC build product {path}')
    name = path.stem.removeprefix('d3d12_')
    if not name.isidentifier() or name in names:
        raise ValueError(f'Invalid or repeated shader entry {name}')
    names.add(name)
    data = path.read_bytes()
    entries.append('inline constexpr unsigned char ' + name + '[] = {\n' +
                   ','.join(str(byte) for byte in data) + '\n};\n')
text = '#pragma once\nnamespace engine::d3d12_shaders {\n' + ''.join(entries) + '}\n'
output.parent.mkdir(parents=True, exist_ok=True)
if not output.exists() or output.read_text() != text:
    output.write_text(text)
