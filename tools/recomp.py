"""Translate Mask.exe (x86) into C++ that clang compiles to native ARM64.
Usage: recomp.py Mask.exe OUTDIR. The generated code derives from your own copy of the game."""

import sys, struct, collections, pefile
from capstone import *
from capstone.x86 import *

exe, out = sys.argv[1:3]
CHECK = '--check' in sys.argv  # debug build: report calls that do not preserve ebx/esi/edi/ebp
NFILES = 24
# C++ run just before the instruction at an address. Both spots hold the camera's half width, computed for a 4:3 screen:
# widening it there makes the game's own clipping and culling show more of the world (src/glide.cpp spreads it out again).
PATCHES = {
    0x542978: 'c->st[(t+1)&7]*=wide_ratio;',  # SimTSViewport: st1 = half width
    0x4B8849: 'if(wide_changed())eax=1;',  # KQCamera: recompute when the window changes
    0x4B8851: 'camera_rect(ebx+0x94);',  # KQCamera: the part of the screen it draws
    0x4B88F2: 'F32(esp+0x5c)*=wide_ratio;F32(esp+0x64)*=wide_ratio;',  # KQCamera: left and right edges
}
PATCHES[0x5076AF] = 'c->st[t]=pick_x(c->st[t]);'  # screen point -> world ray: the only place clicks are converted
PATCHES[0x5076C2] = 'c->st[t]=pick_y(c->st[t]);'
PATCHES[0x507F65] = PATCHES[0x507FCD] = 'c->st[t]*=wide_ratio;'  # apparent size of an object, which picks its level of detail
SYNC = 'c->r[4]=esp;c->top=t;'  # before native code that calls back into the game
PATCHES[0x4897B2] = SYNC + 'c->st[t]-=melee_bonus(edi);'  # hand weapon click: is the target close enough
PATCHES[0x469C30] = SYNC + 'melee_target(ebx);'  # the swing lands: on whom
PATCHES[0x469DFD] = SYNC + 'if(M32(ebx+0x10)==0x80b)F32(ebp-0x60)+=melee_bonus(M32(ebx+0xc74));'  # and is it close enough
PATCHES[0x48A569] = 'M32(ebp-0x14)=picked(M32(ebp-0x14));'
PATCHES[0x48AF50] = 'c->st[t]*=1.5;'  # how far away Connor can use things
PATCHES[0x47D991] = 'on_tick(eax);'  # an object's turn to move: 15 times a second, all at once
PATCHES[0x4476CC] = PATCHES[0x4476DC] = PATCHES[0x4476EC] = 'edx=smooth_bone(edx);'  # one part of a model about to be drawn
PATCHES[0x507C12] = 'smooth_vertex(esi,esp+0x2c,esp+0x38);'  # one of its points, unpacked and about to be placed
PATCHES[0x41C09F] = 'even_step(esi,ecx);'  # an animated object's step for this tick, before it is taken
PATCHES[0x45A691] = PATCHES[0x45A70C] = 'c->st[t]=0;'  # no frame limit, in the menus either: the screen sets the pace
# The limit itself stays as Sierra set it, 15 pictures a second: doors to other worlds and some scenes make the longest step of the
# world's clock a multiple of it. While it was 0 they stopped the clock for good.
PATCHES[0x45A668] = 'F32(esi+0x18)=1/15.f;'
PATCHES[0x471AA6] = 'if(flipping())edi=M32(0x5b7748);'  # which jump: as if Connor were walking backwards
PATCHES[0x43891E] = SYNC + 'if(esi&&no_stagger(M32(ebp-0x10)))esi=0;'  # running into something: no stumble that takes control away
PATCHES[0x441572] = SYNC + 'if(eax)scene_move(eax,M32(ebp+0x14));'  # a script puts someone somewhere
PATCHES[0x4B8C09] = (
    'if(eax)eax=lights_changed(M32(ebx+0x74));'  # dynamic lighting: send every texture again only when a light changed, not for each picture
)
PATCHES[0x520BF5] = (
    'c->st[t]=F32(eax);'  # Sierra thinned the fog on a wall by 80% for every lamp that reaches it, but only in the picture for which its light was made: far away it flashed
)
PATCHES[0x55659B] = 'c->st[t]+=.5;'  # saving the brightness: round it, or every visit to the options makes the game a little darker
PATCHES[0x562A18] = PATCHES[0x562F24] = 'ecx=after_credits();'  # which page comes next
PATCHES[0x4F95B0] = (
    'edx=0;'  # never throw out models and textures just for resting: things on screen may still hold the old ones, and memory is plentiful
)
PATCHES[0x410D31] = (
    'if(!ebx)ebx=0x5ae66e;'  # the list of speech files: one that is not there matches none (0 is read there). Connor takes an unfinished line along to the next world, which has other files
)
WRAPPED = {
    0x471A80: 'jump_start',
    0x567430: 'draw_cursor',
    0x48C570: 'hands_off',
    0x4B8290: 'camera_frame',
    0x4974E0: 'step_mover',
    0x45AA20: 'click_ray',
    0x48A770: 'on_click',
    0x464170: 'weapon_pick',
    0x54EB70: 'message',
    0x5555E0: 'options_open',
    0x555620: 'options_close',
    0x418750: 'draw_model',
    0x478FA0: 'draw_thing',
    0x44D9F0: 'draw_particle',
    0x404730: 'draw_building',
    0x536040: 'sim_step',
    0x546A90: 'decode_sound',
    0x49C030: 'explode',
    0x426EE0: 'save_game',
    0x423F10: 'enter_world',
    0x423C50: 'begin_world',
    0x541780: 'draw_all',
}  # implemented in src/, may call the original as f_<address>_game
REPLACED = {0x4821E0: 'play_avi'}  # game functions implemented in src/ instead
pe = pefile.PE(exe)
im = bytes(pe.get_memory_mapped_image())
B = pe.OPTIONAL_HEADER.ImageBase
md = Cs(CS_ARCH_X86, CS_MODE_32)
md.detail = True
LO = B + pe.sections[0].VirtualAddress
HI = LO + pe.sections[0].Misc_VirtualSize
u32 = lambda a: struct.unpack_from('<I', im, a - B)[0]
relocs = {B + r.rva for b in pe.DIRECTORY_ENTRY_BASERELOC for r in b.entries if r.type == 3}
imports = [
    (x.address, d.dll.decode().upper() + '!' + (x.name.decode() if x.name else str(x.ordinal)))
    for d in pe.DIRECTORY_ENTRY_IMPORT
    for x in d.imports
]
imp_idx = {a: i for i, (a, _) in enumerate(imports)}
R32 = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
REG = {getattr(sys.modules['capstone.x86'], 'X86_REG_' + n.upper()): (n, 4, 0) for n in R32}
for n in R32:
    REG[getattr(sys.modules['capstone.x86'], 'X86_REG_' + n[1:].upper())] = (n, 2, 0)
for n, l, h in (('eax', 'AL', 'AH'), ('ecx', 'CL', 'CH'), ('edx', 'DL', 'DH'), ('ebx', 'BL', 'BH')):
    REG[getattr(sys.modules['capstone.x86'], 'X86_REG_' + l)] = (n, 1, 0)
    REG[getattr(sys.modules['capstone.x86'], 'X86_REG_' + h)] = (n, 1, 8)

cache = {}


def dis(a):
    if a not in cache:
        cache[a] = next(md.disasm(im[a - B : a - B + 16], a), None) if LO <= a < HI else None
    return cache[a]


isjmp = lambda i: i.mnemonic == 'jmp'
iscc = lambda i: i.mnemonic[0] == 'j' and i.mnemonic != 'jmp' or i.mnemonic.startswith('loop')
isend = lambda i: i.mnemonic in ('jmp', 'ret', 'int3', 'hlt')


def table_base(i):
    o = i.operands[0]
    if i.mnemonic == 'jmp' and o.type == X86_OP_MEM and o.mem.scale == 4 and o.mem.index:
        t = o.mem.disp & 0xFFFFFFFF
        if LO <= t < HI:
            return t


def table(t):
    r = []
    while t in relocs and (not r or t not in tables):
        if not LO <= u32(t) < HI:
            break
        r.append(u32(t))
        t += 4
    return r


# --- discovery: entries come from data pointers, call targets and code pointers in operands ---
tables = set()
entries = {B + pe.OPTIONAL_HEADER.AddressOfEntryPoint}
patched = set()
for r in relocs:
    if not LO <= r < HI and LO <= u32(r) < HI:
        entries.add(u32(r))
seen = set()
work = list(entries)
while work:
    a = work.pop()
    while a not in seen:
        i = dis(a)
        if i is None:
            break
        seen.add(a)
        t = table_base(i) if isjmp(i) else None
        if t:
            tables.add(t)
            work += table(t)
        else:
            for off, sz in ((i.imm_offset, i.imm_size), (i.disp_offset, i.disp_size)):
                if off and sz == 4 and a + off in relocs and LO <= u32(a + off) < HI:
                    v = u32(a + off)
                    o0 = i.operands[0] if i.operands else None
                    if off == i.disp_offset:
                        if any(o.type == X86_OP_MEM and o.access & CS_AC_WRITE for o in i.operands):
                            patched.add(v)
                    elif v not in relocs:
                        entries.add(v)
                        work.append(v)
        if (i.group(CS_GRP_JUMP) or i.group(CS_GRP_CALL)) and i.operands and i.operands[0].type == X86_OP_IMM:
            t = i.operands[0].imm & 0xFFFFFFFF
            work.append(t)
            if i.mnemonic == 'call' and LO <= t < HI:
                entries.add(t)
        if isend(i):
            break
        a += i.size

# --- flags ---
ALL = frozenset('czsop')
CC = {
    'o': ('o', 'of'),
    'no': ('o', '!of'),
    'b': ('c', 'cf'),
    'ae': ('c', '!cf'),
    'e': ('z', 'zf'),
    'ne': ('z', '!zf'),
    'be': ('cz', '(cf|zf)'),
    'a': ('cz', '!(cf|zf)'),
    's': ('s', 'sf'),
    'ns': ('s', '!sf'),
    'p': ('p', 'pf'),
    'np': ('p', '!pf'),
    'l': ('so', '(sf!=of)'),
    'ge': ('so', '(sf==of)'),
    'le': ('zso', '(zf|(sf!=of))'),
    'g': ('zso', '!(zf|(sf!=of))'),
}
ARITH = {'add', 'sub', 'cmp', 'and', 'or', 'xor', 'test', 'neg', 'imul', 'mul', 'adc', 'sbb'}


def flag_rw(i):
    m = i.mnemonic
    if iscc(i):
        if m in ('jecxz', 'jcxz', 'loop'):
            return frozenset(), frozenset()
        if m in ('loope', 'loopne'):
            return frozenset('z'), frozenset()
        return frozenset(CC[m[1:]][0]), frozenset()
    if m.startswith('set'):
        return frozenset(CC[m[3:]][0]), frozenset()
    if m.startswith('cmov'):
        return frozenset(CC[m[4:]][0]), frozenset()
    if m in ('adc', 'sbb'):
        return frozenset('c'), ALL
    if m in ARITH:
        return frozenset(), ALL
    if m in ('inc', 'dec'):
        return frozenset(), frozenset('zsop')
    if m in ('shl', 'sal', 'shr', 'sar', 'shld', 'shrd'):
        return frozenset(), ALL if i.operands[-1].type == X86_OP_IMM and i.operands[-1].imm & 31 else frozenset()
    if m in ('rol', 'ror', 'rcl', 'rcr'):
        return frozenset('c') if m[1] == 'c' else frozenset(), frozenset()
    if 'scas' in m or 'cmps' in m:
        return frozenset(), ALL if 'rep' not in m else frozenset()
    if m == 'sahf':
        return frozenset(), frozenset('czsp')
    if m in ('lahf',):
        return frozenset('czsp'), frozenset()
    if m in ('pushfd',):
        return ALL, frozenset()
    if m in ('popfd',):
        return frozenset(), ALL
    if m in ('clc', 'stc', 'bt'):
        return frozenset(), frozenset('c')
    if m == 'cmc':
        return frozenset('c'), frozenset('c')
    if m in ('call', 'ret'):
        return frozenset(), ALL
    return frozenset(), frozenset()


unknown = collections.Counter()


def ea(i, o):
    m = o.mem
    p = []
    if m.base:
        p.append(REG[m.base][0])
    if m.index:
        p.append(REG[m.index][0] + (f'*{m.scale}' if m.scale > 1 else ''))
    d = m.disp & 0xFFFFFFFF
    if i.disp_offset and i.disp_size == 4 and i.address + i.disp_offset in patched:
        p.append(f'M32({i.address + i.disp_offset:#x})')
    elif d or not p:
        p.append(f'{d:#x}u')
    if m.segment == X86_REG_FS:
        p.append('c->fsbase')
    return '+'.join(p)


def rd(i, o):
    if o.type == X86_OP_REG:
        n, s, h = REG[o.reg]
        return n if s == 4 else f'(u{s * 8})({n}>>{h})' if h else f'(u{s * 8}){n}'
    if o.type == X86_OP_IMM:
        s = i.imm_size
        if i.imm_offset and i.address + i.imm_offset in patched:
            return f'(u{o.size * 8})(s{s * 8})M{s * 8}({i.address + i.imm_offset:#x})'
        return f'{o.imm & ((1 << (o.size or 1) * 8) - 1):#x}u'  # capstone gives the 1 of "rcl [x], 1" no size
    return f'M{o.size * 8}({ea(i, o)})'


def wr(i, o, v):
    if o.type == X86_OP_REG:
        n, s, h = REG[o.reg]
        if s == 4:
            return f'{n}={v};'
        mask = ((1 << s * 8) - 1) << h
        return f'{n}=({n}&{~mask & 0xFFFFFFFF:#x}u)|((u32)(u{s * 8})({v})<<{h});'
    return f'M{o.size * 8}({ea(i, o)})={v};'


SPILL = ''.join(f'c->r[{k}]={n};' for k, n in enumerate(R32)) + 'c->top=t;'
LOAD = ''.join(f'{n}=c->r[{k}];' for k, n in enumerate(R32)) + 't=c->top;'
if CHECK:
    LOAD = 'if(ebx!=c->r[3]||ebp!=c->r[5]||esi!=c->r[6]||edi!=c->r[7])clobbered(c,M32(esp),ebx,ebp,esi,edi);' + LOAD


def zsp(live, s):
    r = ''
    if 'z' in live:
        r += 'zf=r==0;'
    if 's' in live:
        r += f'sf=r>>{s * 8 - 1};'
    if 'p' in live:
        r += 'pf=parity(r);'
    return r


S = lambda k: f'c->st[(t+{k})&7]' if k else 'c->st[t]'
POP = 't=(t+1)&7;'
PUSH = lambda v: f'{{double x={v};t=(t-1)&7;c->st[t]=x;}}'


def x87(i):
    b = bytes(i.bytes)
    k = 0
    while b[k] in (0x9B, 0x66, 0x2E, 0x3E, 0x26, 0x64, 0x65):
        k += 1
    op, mr = b[k], b[k + 1]
    reg = (mr >> 3) & 7
    n = mr & 7

    def ar(dst, a, x):  # a op x
        return [
            f'{dst}={a}+{x};',
            f'{dst}={a}*{x};',
            f'fcmp(c,{a},{x});',
            f'fcmp(c,{a},{x});{POP}',
            f'{dst}={a}-{x};',
            f'{dst}={x}-{a};',
            f'{dst}={a}/{x};',
            f'{dst}={x}/{a};',
        ][reg]

    if mr < 0xC0:
        e = ea(i, next(o for o in i.operands if o.type == X86_OP_MEM))
        if op == 0xD8:
            return ar(S(0), S(0), f'(double)F32({e})')
        if op == 0xDC:
            return ar(S(0), S(0), f'F64({e})')
        if op == 0xDA:
            return ar(S(0), S(0), f'(double)(s32)M32({e})')
        if op == 0xDE:
            return ar(S(0), S(0), f'(double)(s16)M16({e})')
        return {
            (0xD9, 0): PUSH(f'F32({e})'),
            (0xD9, 2): f'F32({e})=(float){S(0)};',
            (0xD9, 3): f'F32({e})=(float){S(0)};{POP}',
            (0xD9, 5): f'c->fcw=M16({e});',
            (0xD9, 7): f'M16({e})=c->fcw;',
            (0xDB, 0): PUSH(f'(s32)M32({e})'),
            (0xDB, 2): f'M32({e})=fist32(c,{S(0)});',
            (0xDB, 3): f'M32({e})=fist32(c,{S(0)});{POP}',
            (0xDB, 5): PUSH(f'load80({e})'),
            (0xDB, 7): f'store80({e},{S(0)});{POP}',
            (0xDD, 0): PUSH(f'F64({e})'),
            (0xDD, 2): f'F64({e})={S(0)};',
            (0xDD, 3): f'F64({e})={S(0)};{POP}',
            (0xDD, 7): f'M16({e})=c->fsw|t<<11;',
            (0xDF, 0): PUSH(f'(s16)M16({e})'),
            (0xDF, 2): f'M16({e})=fist16(c,{S(0)});',
            (0xDF, 3): f'M16({e})=fist16(c,{S(0)});{POP}',
            (0xDF, 5): PUSH(f'(double)(s64)M64({e})'),
            (0xDF, 7): f'M64({e})=fist64(c,{S(0)});{POP}',
        }.get((op, reg))
    if op == 0xD8:
        return ar(S(0), S(0), S(n))
    if op in (0xDC, 0xDE):
        if op == 0xDE and mr == 0xD9:
            return f'fcmp(c,{S(0)},{S(1)});t=(t+2)&7;'
        if reg in (2, 3):
            return None
        d = S(n)
        s0 = S(0)
        r = {0: f'{d}={d}+{s0};', 1: f'{d}={d}*{s0};', 4: f'{d}={s0}-{d};', 5: f'{d}={d}-{s0};', 6: f'{d}={s0}/{d};', 7: f'{d}={d}/{s0};'}[
            reg
        ]
        return r + (POP if op == 0xDE else '')
    if op == 0xDD:
        return {
            0: '',
            2: f'{S(n)}={S(0)};',
            3: f'{S(n)}={S(0)};{POP}',
            4: f'fcmp(c,{S(0)},{S(n)});',
            5: f'fcmp(c,{S(0)},{S(n)});{POP}',
        }.get(reg)
    if op == 0xDA and mr == 0xE9:
        return f'fcmp(c,{S(0)},{S(1)});t=(t+2)&7;'
    if op == 0xDB:
        return {0xE3: 'c->fcw=0x37f;c->fsw=0;t=0;', 0xE2: ''}.get(mr)
    if op == 0xDF and mr == 0xE0:
        return 'eax=(eax&0xffff0000u)|c->fsw|t<<11;'
    if op == 0xD9:
        if reg == 0:
            return PUSH(S(n))
        if reg == 1:
            return f'{{double x={S(0)};{S(0)}={S(n)};{S(n)}=x;}}' if n else ''
        s0, s1 = S(0), S(1)
        return {
            0xD0: '',
            0xE0: f'{s0}=-{s0};',
            0xE1: f'{s0}=fabs({s0});',
            0xE4: f'fcmp(c,{s0},0.0);',
            0xE8: PUSH('1.0'),
            0xE9: PUSH('3.321928094887362'),
            0xEA: PUSH('M_LOG2E'),
            0xEB: PUSH('M_PI'),
            0xEC: PUSH('0.30102999566398120'),
            0xED: PUSH('M_LN2'),
            0xEE: PUSH('0.0'),
            0xF0: f'{s0}=exp2({s0})-1.0;',
            0xF1: f'{s1}={s1}*log2({s0});{POP}',
            0xF2: f'{s0}=tan({s0});c->fsw=0;' + PUSH('1.0'),
            0xF3: f'{s1}=atan2({s1},{s0});{POP}',
            0xF6: 't=(t-1)&7;',
            0xF7: POP,
            0xF5: f'{s0}=remainder({s0},{s1});c->fsw=0;',
            0xF8: f'{s0}=fmod({s0},{s1});c->fsw=0;',
            0xFA: f'{s0}=sqrt({s0});',
            0xFB: f'{{double a={s0};{s0}=sin(a);t=(t-1)&7;c->st[t]=cos(a);c->fsw=0;}}',
            0xFC: f'{s0}=fround_cw(c,{s0});',
            0xFD: f'{s0}=scalbn({s0},(int){s1});',
            0xFE: f'{s0}=sin({s0});c->fsw=0;',
            0xFF: f'{s0}=cos({s0});c->fsw=0;',
        }.get(mr)


def emit(i, live, labels, self_entry):
    m = i.mnemonic
    ops = i.operands
    a = i.address
    b0 = next(x for x in i.bytes if x not in (0x9B, 0x66, 0x2E, 0x3E, 0x26, 0x64, 0x65)) if any(x != 0x9B for x in i.bytes) else 0

    def go(t):
        if t in labels:
            return f'goto L_{t:x};'
        if t in entries:
            return f'{{{SPILL}f_{t:x}(c);return;}}'
        return f'{{{SPILL}bad_insn(c,{t:#x});}}'

    if 0xD8 <= b0 <= 0xDF:
        return x87(i)
    if m in ('nop', 'wait', 'cli', 'sti'):
        return ''
    if m == 'mov':
        if any(o.type == X86_OP_REG and o.reg not in REG for o in ops):
            return None
        return wr(i, ops[0], rd(i, ops[1]))
    if m == 'lea':
        return wr(i, ops[0], ea(i, ops[1]))
    if m == 'push':
        if ops[0].type == X86_OP_REG and ops[0].reg not in REG:
            return None
        if ops[0].size == 2 and i.bytes[0] == 0x66:
            return f'{{u16 v={rd(i, ops[0])};esp-=2;M16(esp)=v;}}'
        if ops[0].type == X86_OP_IMM:
            if i.imm_offset and a + i.imm_offset in patched:
                return f'esp-=4;M32(esp)=M32({a + i.imm_offset:#x});'
            return f'esp-=4;M32(esp)={ops[0].imm & 0xFFFFFFFF:#x}u;'
        return f'{{u32 v={rd(i, ops[0])};esp-=4;M32(esp)=v;}}'
    if m == 'pop':
        if ops[0].type == X86_OP_REG and ops[0].reg not in REG:
            return None
        w = ops[0].size
        return f'{{u32 v=M{w * 8}(esp);esp+={w};{wr(i, ops[0], "v")}}}'
    if m == 'leave':
        return 'esp=ebp;ebp=M32(esp);esp+=4;'
    if m == 'call':
        o = ops[0]
        ret = a + i.size
        pre = f'esp-=4;M32(esp)={ret:#x}u;{SPILL}'
        if o.type == X86_OP_IMM:
            t = o.imm & 0xFFFFFFFF
            j = dis(t)
            if (
                j
                and j.mnemonic == 'jmp'
                and j.operands[0].type == X86_OP_MEM
                and j.operands[0].mem.disp in imp_idx
                and not j.operands[0].mem.base
                and not j.operands[0].mem.index
            ):
                return f'{pre}import_fn[{imp_idx[j.operands[0].mem.disp]}](c);{LOAD}'
            return f'{pre}f_{t:x}(c);{LOAD}' if LO <= t < HI else None
        if o.type == X86_OP_MEM and not o.mem.base and not o.mem.index and o.mem.disp in imp_idx:
            return f'{pre}import_fn[{imp_idx[o.mem.disp]}](c);{LOAD}'
        return f'{{u32 v={rd(i, o)};{pre}call_addr(c,v);{LOAD}}}'
    if m == 'ret':
        n = 4 + (ops[0].imm if ops else 0)
        chk = f'if(esp!=esp0)clobbered(c,{a:#x},esp0,esp,0,0);' if CHECK else ''
        return f'{chk}esp+={n};{SPILL}return;'
    if m == 'jmp':
        o = ops[0]
        if o.type == X86_OP_IMM:
            return go(o.imm & 0xFFFFFFFF)
        t = table_base(i)
        if t and not o.mem.base:
            cases = ''.join(f'case {k}:goto L_{x:x};' for k, x in enumerate(table(t)))
            return f'switch({REG[o.mem.index][0]}){{{cases}default:{{u32 v={rd(i, o)};{SPILL}call_addr(c,v);return;}}}}'
        if o.type == X86_OP_MEM and not o.mem.base and not o.mem.index and o.mem.disp in imp_idx:
            return f'{SPILL}import_fn[{imp_idx[o.mem.disp]}](c);return;'
        return f'{{u32 v={rd(i, o)};{SPILL}call_addr(c,v);return;}}'
    if iscc(i):
        t = ops[0].imm & 0xFFFFFFFF
        cond = {'jecxz': '!ecx', 'loop': '--ecx', 'loope': '(--ecx&&zf)', 'loopne': '(--ecx&&!zf)'}.get(m) or CC[m[1:]][1]
        return f'if({cond}){go(t)}'
    if m.startswith('set'):
        return wr(i, ops[0], f'(u8)({CC[m[3:]][1]})')
    if m in ('add', 'sub', 'cmp', 'and', 'or', 'xor', 'test', 'adc', 'sbb'):
        s = ops[0].size
        T = f'u{s * 8}'
        hb = s * 8 - 1
        r = f'{{{T} a={rd(i, ops[0])},b={rd(i, ops[1])};'
        C = {'add': '+', 'sub': '-', 'cmp': '-', 'and': '&', 'test': '&', 'or': '|', 'xor': '^', 'adc': '+', 'sbb': '-'}[m]
        extra = f'{C}cf' if m in ('adc', 'sbb') else ''
        r += f'{T} r=a{C}b{extra};'
        if m in ('add', 'adc'):
            if 'c' in live:
                r += f'cf=((u64)a+b{extra})>>{s * 8}&1;'
            if 'o' in live:
                r += f'of=(u32)((a^r)&(b^r))>>{hb}&1;'
        elif m in ('sub', 'cmp', 'sbb'):
            if 'c' in live:
                r += 'cf=a<b;' if m != 'sbb' else 'cf=(u64)a<(u64)b+cf;'
            if 'o' in live:
                r += f'of=(u32)((a^b)&(a^r))>>{hb}&1;'
        else:
            if 'c' in live:
                r += 'cf=0;'
            if 'o' in live:
                r += 'of=0;'
        r += zsp(live, s)
        if m not in ('cmp', 'test'):
            r += wr(i, ops[0], 'r')
        return r + '}'
    if m in ('inc', 'dec', 'neg', 'not'):
        s = ops[0].size
        T = f'u{s * 8}'
        top = 1 << (s * 8 - 1)
        r = f'{{{T} a={rd(i, ops[0])};{T} r=' + {'inc': 'a+1', 'dec': 'a-1', 'neg': '-a', 'not': '~a'}[m] + ';'
        if m != 'not':
            if 'c' in live and m == 'neg':
                r += 'cf=a!=0;'
            if 'o' in live:
                r += f'of=r=={top if m != "dec" else top - 1:#x}u;'
            r += zsp(live, s)
        return r + wr(i, ops[0], 'r') + '}'
    if m in ('shl', 'sal', 'shr', 'sar'):
        s = ops[0].size
        w = s * 8
        T = f'u{w}'
        r = f'{{{T} a={rd(i, ops[0])};u32 n=({rd(i, ops[1])})&31;if(n){{'
        if m in ('shl', 'sal'):
            r += f'{T} r=(u64)a<<n;'
            if live & set('co'):
                r += f'cf=((u64)a<<n)>>{w}&1;'
            if 'o' in live:
                r += f'of=(r>>{w - 1})^cf;'
        else:
            r += f'{T} r=(s64)({"s" if m == "sar" else "u"}{w})a>>n;'
            if 'c' in live:
                r += f'cf=(s64)(s{w})a>>(n-1)&1;' if m == 'sar' else 'cf=(u64)a>>(n-1)&1;'
            if 'o' in live:
                r += 'of=0;' if m == 'sar' else f'of=a>>{w - 1};'
        return r + zsp(live, s) + wr(i, ops[0], 'r') + '}}'
    if m in ('rol', 'ror'):
        s = ops[0].size
        w = s * 8
        T = f'u{w}'
        x = f'(a<<n)|(a>>(({w}-n)&{w - 1}))' if m == 'rol' else f'(a>>n)|(a<<(({w}-n)&{w - 1}))'
        cf = 'cf=r&1;' if m == 'rol' else f'cf=r>>{w - 1};'
        return f'{{{T} a={rd(i, ops[0])};u32 n=({rd(i, ops[1])})&{w - 1};{T} r={x};{cf if "c" in live else ""}{wr(i, ops[0], "r")}}}'
    if m in ('rcl', 'rcr'):
        s = ops[0].size
        w = s * 8
        T = f'u{w}'
        st = f'u32 o=a>>{w - 1};a=(a<<1)|cf;cf=o;' if m == 'rcl' else f'u32 o=a&1;a=(a>>1)|((u64)cf<<{w - 1});cf=o;'
        return f'{{{T} a={rd(i, ops[0])};for(u32 n=({rd(i, ops[1])})&31;n;n--){{{st}}}{wr(i, ops[0], "a")}}}'
    if m in ('shld', 'shrd') and ops[0].size == 4:
        x = '(a<<n)|(b>>(32-n))' if m == 'shld' else '(a>>n)|(b<<(32-n))'
        cf = 'cf=a>>(32-n)&1;' if m == 'shld' else 'cf=a>>(n-1)&1;'
        return f'{{u32 a={rd(i, ops[0])},b={rd(i, ops[1])},n=({rd(i, ops[2])})&31;if(n){{u32 r={x};{cf if "c" in live else ""}{zsp(live, 4)}{wr(i, ops[0], "r")}}}}}'
    if m in ('movzx', 'movsx'):
        return wr(i, ops[0], f'(u32)({"s" if m == "movsx" else "u"}{ops[1].size * 8}){rd(i, ops[1])}')
    if m == 'imul' and len(ops) > 1:
        s = ops[0].size
        x, y = (ops[0], ops[1]) if len(ops) == 2 else (ops[1], ops[2])
        fl = f'cf=of=(p!=(s{s * 8})p);' if live & set('co') else ''
        return f'{{s64 p=(s64)(s{s * 8}){rd(i, x)}*(s{s * 8}){rd(i, y)};{fl}{wr(i, ops[0], f"(u{s * 8})p")}}}'
    if m in ('mul', 'imul'):
        s = ops[0].size
        g = 's' if m == 'imul' else 'u'
        w = s * 8
        fl = f'cf=of=(p!=({g}64)({g}{w})p);' if live & set('co') else ''
        head = f'{{{g}64 p=({g}64)({g}{w})eax*({g}{w}){rd(i, ops[0])};{fl}'
        if s == 4:
            return head + 'eax=(u32)p;edx=(u32)((u64)p>>32);}'
        if s == 2:
            return head + 'eax=(eax&0xffff0000u)|(u16)p;edx=(edx&0xffff0000u)|(u16)(p>>16);}'
        return head + 'eax=(eax&0xffff0000u)|(u16)p;}'
    if m in ('div', 'idiv'):
        s = ops[0].size
        g = 's' if m == 'idiv' else 'u'
        if s == 4:
            return f'{{{g}64 n=({g}64)((u64)edx<<32|eax);{g}64 d=({g}32){rd(i, ops[0])};if(!d)bad_insn(c,{a:#x});eax=(u32)(n/d);edx=(u32)(n%d);}}'
        if s == 2:
            return f'{{{g}32 n=({g}32)(edx<<16|(u16)eax);{g}32 d=({g}16){rd(i, ops[0])};if(!d)bad_insn(c,{a:#x});eax=(eax&0xffff0000u)|(u16)(n/d);edx=(edx&0xffff0000u)|(u16)(n%d);}}'
        return f'{{{g}32 n=({g}16)eax;{g}32 d=({g}8){rd(i, ops[0])};if(!d)bad_insn(c,{a:#x});eax=(eax&0xffff0000u)|(u8)(n/d)|(u32)(u8)(n%d)<<8;}}'
    if m == 'cdq':
        return 'edx=(u32)((s32)eax>>31);'
    if m == 'cwde':
        return 'eax=(u32)(s16)eax;'
    if m == 'cbw':
        return 'eax=(eax&0xffff0000u)|(u16)(s8)eax;'
    if m == 'cwd':
        return 'edx=(edx&0xffff0000u)|(u16)((s16)eax>>15);'
    if m == 'xchg':
        return (
            f'{{u32 x={rd(i, ops[0])},y={rd(i, ops[1])};{wr(i, ops[0], "y")}{wr(i, ops[1], "x")}}}'
            if ops[0].type == X86_OP_REG
            else f'{{u32 A={ea(i, ops[0])};u32 x=M{ops[0].size * 8}(A),y={rd(i, ops[1])};M{ops[0].size * 8}(A)=y;{wr(i, ops[1], "x")}}}'
        )
    if m == 'bswap':
        return wr(i, ops[0], f'__builtin_bswap32({rd(i, ops[0])})')
    if m == 'bt' and ops[0].type == X86_OP_REG:
        return f'cf={rd(i, ops[0])}>>({rd(i, ops[1])}&31)&1;'
    if m == 'xlatb':
        return 'eax=(eax&0xffffff00u)|M8(ebx+(u8)eax);'
    if m == 'sahf':
        return '{u32 h=eax>>8;cf=h&1;pf=h>>2&1;zf=h>>6&1;sf=h>>7&1;}'
    if m == 'lahf':
        return 'eax=(eax&0xffff00ffu)|(cf|2|pf<<2|zf<<6|sf<<7)<<8;'
    if m == 'pushfd':
        return 'esp-=4;M32(esp)=cf|2|pf<<2|zf<<6|sf<<7|df<<10|of<<11|0x200;'
    if m == 'popfd':
        return '{u32 v=M32(esp);esp+=4;cf=v&1;pf=v>>2&1;zf=v>>6&1;sf=v>>7&1;df=v>>10&1;of=v>>11&1;}'
    if m in ('clc', 'stc', 'cmc'):
        return {'clc': 'cf=0;', 'stc': 'cf=1;', 'cmc': 'cf=!cf;'}[m]
    if m in ('cld', 'std'):
        return f'df={int(m == "std")};'
    if m == 'pushal':
        return '{u32 s=esp;' + ''.join(f'esp-=4;M32(esp)={"s" if n == "esp" else n};' for n in R32) + '}'
    if m == 'popal':
        return ''.join(f'{"" if n == "esp" else n + "=M32(esp);"}esp+=4;' for n in reversed(R32))
    q = m.split()
    base = q[-1]
    rep = q[0] if len(q) > 1 else ''
    if (
        base[:-1] in ('movs', 'stos', 'lods', 'scas', 'cmps')
        and base[-1] in 'bwd'
        and not any(o.type == X86_OP_MEM and o.mem.segment == X86_REG_FS for o in ops)
    ):
        z = {'b': 1, 'w': 2, 'd': 4}[base[-1]]
        k = base[:-1]
        w = z * 8
        st = f'(df?-{z}u:{z}u)'
        if k == 'movs':
            return f'rep_movs(edi,esi,ecx,{z},df);ecx=0;' if rep else f'M{w}(edi)=M{w}(esi);edi+={st};esi+={st};'
        if k == 'stos':
            return f'rep_stos(edi,eax,ecx,{z},df);ecx=0;' if rep else f'M{w}(edi)=(u{w})eax;edi+={st};'
        if k == 'lods':
            return None if rep else f'{wr(i, ops[0], f"M{w}(esi)")}esi+={st};'
        x, y = (f'(u{w})eax', f'M{w}(edi)') if k == 'scas' else (f'M{w}(esi)', f'M{w}(edi)')
        body = f'u{w} a={x},b={y},r=a-b;edi+={st};' + (f'esi+={st};' if k == 'cmps' else '')
        fl = f'zf=r==0;cf=a<b;sf=r>>{w - 1};of=(u32)((a^b)&(a^r))>>{w - 1}&1;pf=parity(r);'
        if not rep:
            return f'{{{body}{fl}}}'
        return f'while(ecx){{ecx--;{body}{fl}if({"zf" if rep == "repne" else "!zf"})break;}}'
    return None


def func(e):
    labels = set()
    todo = [e]
    insns = {}
    targets = {e}
    while todo:
        a = todo.pop()
        while a not in insns:
            if a != e and a in entries:
                break
            i = dis(a)
            insns[a] = i
            if i is None:
                break
            if isjmp(i) or iscc(i):
                o = i.operands[0]
                if o.type == X86_OP_IMM:
                    ts = [o.imm & 0xFFFFFFFF]
                else:
                    ts = table(table_base(i)) if table_base(i) and not o.mem.base else []
                for t in ts:
                    if o.type == X86_OP_IMM and t != e and t in entries:
                        continue
                    if LO <= t < HI:
                        targets.add(t)
                        todo.append(t)
            if isend(i):
                break
            a += i.size
    labels = targets
    order = sorted(insns)
    # flag liveness
    succ = {}
    rw = {}
    for a in order:
        i = insns[a]
        if i is None:
            succ[a] = []
            rw[a] = (frozenset(), ALL)
            continue
        s = []
        if isjmp(i) or iscc(i):
            o = i.operands[0]
            if o.type == X86_OP_IMM:
                s.append(o.imm & 0xFFFFFFFF)
            elif table_base(i) and not o.mem.base:
                s += table(table_base(i))
        if not isend(i):
            s.append(a + i.size)
        succ[a] = s
        rw[a] = flag_rw(i)
    livein = dict.fromkeys(order, frozenset())
    liveout = dict.fromkeys(order, frozenset())
    ch = True
    while ch:
        ch = False
        for a in reversed(order):
            lo = frozenset().union(*(livein.get(s, frozenset()) for s in succ[a]))
            li = rw[a][0] | (lo - rw[a][1])
            if lo != liveout[a] or li != livein[a]:
                liveout[a] = lo
                livein[a] = li
                ch = True
    if livein.get(e):
        warn.append(f'{e:#x}: flags {"".join(livein[e])} live at entry')
    L = [
        f'void f_{e:x}(Ctx*c){{u32 '
        + ','.join(f'{n}=c->r[{k}]' for k, n in enumerate(R32))
        + ',t=c->top,cf=0,zf=0,sf=0,of=0,pf=0,df=0'
        + (',esp0=esp;' if CHECK else ';')
    ]
    if order[0] != e:
        L.append(f'goto L_{e:x};')
    for n, a in enumerate(order):
        i = insns[a]
        s = f'L_{a:x}:;' if a in labels else ''
        x = None
        if i is not None:
            if i.mnemonic == 'call' and liveout[a]:
                warn.append(f'{a:#x}: flags {"".join(liveout[a])} used after call')
            try:
                x = emit(i, liveout[a], insns, e)
            except KeyError:
                x = None
        if x is None:
            if i is not None:
                unknown[i.mnemonic] += 1
                bad.append(f'{a:#x} {i.mnemonic} {i.op_str} in {e:#x}')
            s += f'{SPILL}bad_insn(c,{a:#x});'
            L.append(s)
            continue
        s += PATCHES.get(a, '') + x
        if not isend(i):
            nx = a + i.size
            if nx not in insns:
                s += f'{{{SPILL}f_{nx:x}(c);return;}}' if nx in entries else f'{{{SPILL}bad_insn(c,{nx:#x});}}'
            elif n + 1 >= len(order) or order[n + 1] != nx:
                s += f'goto L_{nx:x};'
                labels.add(nx)
        L.append(s)
    txt = '\n'.join(L)
    # labels added late for overlapping code, and table targets that are other entries
    for t in labels:
        if f'\nL_{t:x}:;' not in txt:
            p = f'L_{t:x}:;'
            if t in insns:
                k = order.index(t) + (2 if order[0] != e else 1)
                L[k] = p + L[k]
            else:
                L.append(f'{p}{{{SPILL}f_{t:x}(c);return;}}')
    return '\n'.join(L) + '\n}\n'


warn = []
bad = []
entries = {e for e in entries if LO <= e < HI and dis(e) is not None}
es = sorted(entries)
bodies = [f'void {REPLACED[e]}(Ctx*);void f_{e:x}(Ctx*c){{{REPLACED[e]}(c);}}\n' if e in REPLACED else func(e) for e in es]
for k, e in enumerate(es):
    if e in WRAPPED:
        bodies[k] = (
            bodies[k].replace(f'void f_{e:x}(', f'void f_{e:x}_game(', 1)
            + f'void {WRAPPED[e]}(Ctx*);void f_{e:x}(Ctx*c){{{WRAPPED[e]}(c);}}\n'
        )
protos = ''.join(f'void f_{e:x}(Ctx*);' + ('\n' if n % 8 == 7 else '') for n, e in enumerate(es))
open(f'{out}/protos.h', 'w').write('#include "cpu.h"\n' + protos)
total = sum(map(len, bodies))
k = 0
cur = []
size = 0


def flush():
    global cur, size, k
    open(f'{out}/code{k:02}.cpp', 'w').write('#include "protos.h"\n' + ''.join(cur))
    k += 1
    cur = []
    size = 0


for b in bodies:
    cur.append(b)
    size += len(b)
    if size > total / NFILES and k < NFILES - 1:
        flush()
flush()
with open(f'{out}/tables.cpp', 'w') as f:
    f.write('#include "protos.h"\nextern const CodeEntry code_table[]={\n' + ''.join(f'{{{e:#x},f_{e:x}}},\n' for e in es) + '{0,0}};\n')
    f.write(f'const int import_count={len(imports)};\nFn import_fn[{len(imports)}];\nextern const ImportEntry import_table[]={{\n')
    f.write(''.join(f'{{{a:#x},"{n}"}},\n' for a, n in imports) + '{0,0}};\n')
print(f'{len(es)} functions, {len(seen)} instructions, {len(tables)} jump tables, {len(patched)} patched spots, {total >> 20} MB of C++')
print('untranslated:', sum(unknown.values()), dict(unknown))
print('\n'.join(bad[:40]))
print('warnings', len(warn), *warn[:20], sep='\n')
