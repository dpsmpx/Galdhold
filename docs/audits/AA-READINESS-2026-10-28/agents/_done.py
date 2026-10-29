#!/usr/bin/env python3
"""done.py DONE_ID [NEXT_ID] — отметить направление завершённым, следующее — «идёт», пересобрать индекс."""
import re, subprocess, sys
A='/home/user/Galdhold/docs/audits/AA-READINESS-2026-10-28'
done, nxt = sys.argv[1], (sys.argv[2] if len(sys.argv) > 2 else None)
out = subprocess.run(['python3','-I',A+'/agents/_build_register.py','--counts'],capture_output=True,text=True).stdout
cnt = '—'
for ln in out.splitlines():
    if ln.startswith(done+'.md\t'):
        d = dict(x.split('=') for x in ln.split('\t')[1:])
        cnt = f"{d['S1']}/{d['S2']}/{d['S3']}/{d['S4']}"
p = A+'/00-STATUS.md'; s = open(p,encoding='utf-8').read()
def setrow(i, state, c=None):
    global s
    rx = re.compile(r'^(\| \d+ \| '+re.escape(i)+r' \|[^|]*\|[^|]*\|) [^|]* \| [^|]* \|$', re.M)
    m = rx.search(s); assert m, i
    s = s[:m.start()] + f"{m.group(1)} {state} | {c if c else '—'} |" + s[m.end():]
setrow(done, 'завершено', cnt)
if nxt: setrow(nxt, 'идёт')
open(p,'w',encoding='utf-8').write(s)
idx = subprocess.run(['python3','-I',A+'/agents/_build_register.py','--md'],capture_output=True,text=True).stdout
open(A+'/agents/_INDEX.md','w',encoding='utf-8').write('# Индекс находок (черновой)\n\nСобран `agents/_build_register.py --md` из отчётов. Только ID и заголовки — подробности в отчётах.\n\n'+idx)
print(done, cnt, '| итого:', out.strip().splitlines()[-1])
