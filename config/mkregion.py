"""Inexact region for X87_INEXACT_RANGES: D3DXTex (texture codec) functions whose results
are only pixels.  A region boundary must be crossed with an empty x87 stack, so exclude
functions that call out to anything taking or returning a value in ST(0) (_ftol, _CI*,
float-returning functions), and float-returning functions called from outside.

usage: mkregion.py <Open-BFME reverse/functions.csv> <lotrbfme.exe> > texture-ranges.txt

Output: line 1 the ranges as guest addresses (X87_INEXACT_RANGES), line 2 the
same ranges as file offset+length, line 3 the sha256 of those bytes. bfme uses
the ranges only when the installed exe's bytes there hash to line 3, so a ladder
update that leaves the texture code alone keeps them, and one that moves it
turns them off instead of applying them to the wrong code.
Needs pip packages pefile and capstone."""
import csv,pefile,capstone,re,sys
fns={}
for r in csv.reader(open(sys.argv[1])):
    try: a=int(r[2],16)+0x400000; n=int(r[3])
    except: continue
    fns[a]=(n,r[0])
pe=pefile.PE(sys.argv[2])
imps={}
for d in pe.DIRECTORY_ENTRY_IMPORT:
    for i in d.imports: imps[i.address]=(i.name or b'?').decode()
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32)
def resolve(t):
    """follow j_/ji_ thunks to a name"""
    for _ in range(4):
        if t not in fns: return hex(t)
        n,name=fns[t]
        if not re.match(r'\?ji?_',name): return name
        i=next(md.disasm(pe.get_data(t-0x400000,n),t))
        if i.mnemonic!='jmp': return name
        if '[' in i.op_str: return imps.get(int(i.op_str.split('[')[1].rstrip(']'),16),'IMP?')
        t=int(i.op_str,16)
    return hex(t)
def floatret(name):
    if name.startswith(('_ftol','_CI','__ftol')) : return True
    m=re.search(r'@@(.*)$',name)
    if not name.startswith('?') or not m: return None
    s=m.group(1)
    if len(s)<3: return None
    return s[2] in 'MNO'
calls={}; callers={}
for a,(n,name) in fns.items():
    out=set()
    for i in md.disasm(pe.get_data(a-0x400000,n),a):
        if i.mnemonic=='call':
            try: t=int(i.op_str,16)
            except: continue
            out.add(t); callers.setdefault(t,set()).add(a)
    calls[a]=out
region={a for a,(n,name) in fns.items() if 'D3DXTex@@' in name}
changed=True
while changed:
    changed=False
    for a in sorted(region):
        bad=None
        for t in calls[a]:
            if t in region: continue
            nm=resolve(t); fr=floatret(nm)
            if fr is None and not re.match(r'^(memcpy|memset|_?str|\?\?[23_])',nm) and not nm.startswith('?'):
                # unmangled outside callee of unknown type: allow only known-safe CRT names
                if nm not in ('setlocale','sscanf','_setjmp3','IMP?') and not nm.startswith('_png') and not nm.startswith('_jpeg'): bad=nm
            if fr: bad=nm
        if floatret(fns[a][1]) and any(c not in region for c in callers.get(a,())): bad='float return called from outside'
        if bad:
            region.discard(a); changed=True
            print('exclude',fns[a][1][:70],'->',bad[:50],file=sys.stderr)
rng=[]
for a in sorted(region):
    n=fns[a][0]
    if rng and a<=rng[-1][1]: rng[-1][1]=max(rng[-1][1],a+n)
    elif rng and a-rng[-1][1]<=16 and all(not(rng[-1][1]<=b<a) for b in fns): rng[-1][1]=a+n
    else: rng.append([a,a+n])
import hashlib
data=open(sys.argv[2],'rb').read()
offs=[(pe.get_offset_from_rva(a-0x400000),b-a) for a,b in rng]
print(','.join(f'{a:#x}-{b:#x}' for a,b in rng))
print(','.join(f'{o}+{n}' for o,n in offs))
print(hashlib.sha256(b''.join(data[o:o+n] for o,n in offs)).hexdigest())
print(len(region),'functions',len(rng),'ranges',file=sys.stderr)
