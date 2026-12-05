# Generates common/arch/headless/key_table.inc from the SDL2 key table.
import ast
BS=chr(92)
src=open('common/arch/sdl/key.cpp',encoding='utf-8').read().split('\n')
out=[];skip=False
for l in src[46:380]:
    t=l.strip()
    if t.startswith('#if SDL_MAJOR_VERSION == 1'): skip=True; continue
    if t.startswith('#endif'): skip=False; continue
    if t.startswith('#') or skip or not t.startswith('{'): continue
    text,asc=ast.literal_eval('('+t[1:t.index('SDLK')]+')')
    out.append((text,asc))
print(len(out))
def esc(s,q): return s.replace(BS,BS+BS).replace(q,BS+q)
def cstr(s): return '"'+esc(s,'"')+'"'
def cchr(a):
    if isinstance(a,int): return str(a)
    return "'"+esc(a,"'")+"'"
open('common/arch/headless/key_table.inc','w').write('// Generated from the SDL key table; the SDL keycode column is zero.\n// Entry N describes Descent keycode N.  Trailing entries are zero-initialized.\n'+'\n'.join('{ %s, %s, 0 },'%(cstr(n),cchr(a)) for n,a in out)+'\n')
