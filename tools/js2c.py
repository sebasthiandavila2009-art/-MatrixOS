#!/usr/bin/env python3
"""Turn a JavaScript file into a C header: static const char NAME[] = "...";"""
import sys
src, out, name = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(src, encoding='utf-8').read()
with open(out, 'w', encoding='utf-8') as f:
    f.write('/* Made from %s by tools/js2c.py: edit that file instead. */\n' % src)
    f.write('static const char %s[] =\n' % name)
    for line in text.split('\n'):
        esc = line.replace('\\', '\\\\').replace('"', '\\"').replace('??', '?\\?')
        f.write('    "%s\\n"\n' % esc)
    f.write(';\n')
