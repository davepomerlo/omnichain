#!/usr/bin/env python3
"""Checks every .ocpreset in community-presets/ (run by CI on each pull request).

A preset passes when it is an OmniChain preset with sane values, uses only factory-library files (stored as
"OmniChain Library/..."), contains no personal paths, and is small. Prints one line per problem."""
import math, pathlib, re, sys
import xml.etree.ElementTree as ET

root = pathlib.Path(__file__).resolve().parents[1]
folder = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'community-presets'

# effect count from the enum in Effects.h (so new effects need no edit here)
enum = re.search(r'enum EffectType\s*\{(.*?)NumEffectTypes', (root / 'Source/dsp/Effects.h').read_text(), re.S).group(1)
enum = re.sub(r'//.*', '', enum)
num_types = len([t for t in enum.replace('\n', ' ').split(',') if t.strip()])
library = root / 'library'
param_re = re.compile(r'^(s[1-8]_(type|byp|mix|lvl|p[1-8])|in|out|mix|snap)$')
limits = {'type': (0, num_types - 1), 'byp': (0, 1), 'mix': (0, 100), 'lvl': (-60, 12), 'in': (-60, 24), 'out': (-60, 24), 'snap': (1, 8)}

def check(path):
    problems = []
    if path.stat().st_size > 256 * 1024: problems.append('larger than 256 KB')
    try: tree = ET.parse(path)
    except ET.ParseError as e: return ['not valid XML: %s' % e]
    st = tree.getroot()
    if st.tag != 'OmniChainState': return ['not an OmniChain preset (root is <%s>)' % st.tag]
    fv = st.get('formatVersion', '1')
    if not fv.isdigit() or int(fv) > 3: problems.append('formatVersion %s is newer than this OmniChain' % fv)
    text = path.read_text(encoding='utf-8', errors='replace')
    if re.search(r'([A-Za-z]:\\\\|[A-Za-z]:\\|/Users/|/home/|\\Users\\)', text): problems.append('contains a personal folder path - re-export it with OmniChain 2.7 or later')
    for k, v in st.attrib.items():
        if re.match(r'^res[1-8]b?$', k) and v:
            if not v.startswith('OmniChain Library/'): problems.append('%s uses your own file (%s) - only factory-library files can be shared' % (k, v)); continue
            if not (library / v[len('OmniChain Library/'):]).is_file(): problems.append('%s: no such factory-library file: %s' % (k, v))
    for p in st.iter('PARAM'):
        pid, val = p.get('id', ''), p.get('value', '')
        if not param_re.match(pid): problems.append('unknown parameter %s' % pid); continue
        try: x = float(val)
        except ValueError: problems.append('%s is not a number' % pid); continue
        if not math.isfinite(x): problems.append('%s is not finite' % pid); continue
        key = pid.split('_')[-1] if '_' in pid else pid
        if key.startswith('p'): lo, hi = 0.0, 1.0
        else: lo, hi = limits.get(key, (-1e9, 1e9))
        if not (lo - 1e-6 <= x <= hi + 1e-6): problems.append('%s = %s is outside %s..%s' % (pid, val, lo, hi))
        if key == 'type' and x != int(x): problems.append('%s must be a whole number' % pid)
    for m in st.iter('Mod'):
        if not (0 <= int(m.get('i', '-1')) <= 3): problems.append('modulator index out of range')
        if not (0 <= int(m.get('src', '0')) <= 4): problems.append('modulator source out of range')
        for t in ('1', '2'):
            if not (-1 <= int(m.get('slot' + t, '-1')) <= 7) or not (-1.0 <= float(m.get('depth' + t, '0')) <= 1.0): problems.append('modulator target %s out of range' % t)
    return problems

files = sorted(folder.glob('*.ocpreset'))
bad = 0
for f in files:
    for p in check(f):
        print('%s: %s' % (f.name, p)); bad += 1
others = [f.name for f in folder.iterdir() if f.is_file() and f.suffix not in ('.ocpreset', '.md')]
for o in others: print('%s: only .ocpreset files (and README.md) belong here' % o); bad += 1
print('%d presets checked, %d problems' % (len(files), bad))
sys.exit(1 if bad else 0)
