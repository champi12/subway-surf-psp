#!/usr/bin/env python3
"""Quita lo repetido entre las carpetas de los mapas de una copia de data/ (la de dist/, al armar el juego).

Cada mapa (data/, data/w15, data/w16...) lleva su tex.bin, mesh.bin, anim.bin, sfx.bin y sfxbig.bin completos, y
gran parte es igual en todos (personajes, tablas, monedas, power-ups, la interfaz). Aqui:

  - texturas: las que estan, byte a byte, en dos mapas o mas van una sola vez a data/pool_tex.bin. En el tex.bin de
    cada mapa queda su cabecera (nombre, tamano, formato) con la posicion en pool_tex.bin y el bit 31 en el directorio.
  - mallas: igual, a data/pool_mesh.bin. En mesh.bin queda "POOL" + posicion + tamano y el bit 31 en el directorio.
  - anim.bin, sfx.bin y sfxbig.bin iguales a los de otro mapa: se borran y queda NOMBRE.ref con la ruta del otro.

El juego (src/data.c) lee igual: las texturas se siguen leyendo de una en una al usarlas y las mallas se cargan
igual en la RAM; solo cambia de que archivo. No toca data/ (lo genera extract.py): se usa sobre la copia.

    python3 tools/dedupe.py dist/PSP/GAME/SUBWAY/data
"""
import hashlib
import os
import struct
import sys

FLAG = 0x80000000


def map_dirs(root):
    out = [root] if os.path.isfile(os.path.join(root, 'world.bin')) else []
    for d in sorted(os.listdir(root)):
        p = os.path.join(root, d)
        if os.path.isdir(p) and os.path.isfile(os.path.join(p, 'world.bin')):
            out.append(p)
    return out


def align(b, a, mod=0):
    """rellena b con ceros hasta que len(b) % a == mod"""
    pad = (mod - len(b)) % a
    b += b'\0' * pad


# ---------------------------------------------------------------- texturas (SST1)
def read_sst1(path):
    b = open(path, 'rb').read()
    if b[:4] != b'SST1':
        raise SystemExit('%s: no es SST1' % path)
    n = struct.unpack_from('<I', b, 4)[0]
    offs = struct.unpack_from('<%dI' % n, b, 8)
    ents = []
    for o in offs:
        if o & FLAG:
            raise SystemExit('%s ya pasado por dedupe.py: usa una copia nueva de data/' % path)
        hdr = b[o:o + 48]
        pal, data = struct.unpack_from('<II', hdr, 40)
        ents.append((hdr, b[o + 48:o + 48 + pal + data]))
    return ents


def write_sst1(path, ents, pooled):
    n = len(ents)
    hdr_len = 8 + 4 * n
    body = bytearray()
    offs = []
    base = hdr_len + (16 - hdr_len % 16) % 16
    for hdr, payload in ents:
        align(body, 16)
        po = pooled.get(hashlib.sha1(payload).digest()) if payload else None
        if po is not None:
            offs.append((base + len(body)) | FLAG)
            body += hdr + struct.pack('<I', po)
        else:
            offs.append(base + len(body))
            body += hdr + payload
    out = bytearray(b'SST1') + struct.pack('<I', n) + struct.pack('<%dI' % n, *offs)
    out += b'\0' * (base - len(out))
    out += body
    open(path, 'wb').write(out)


# ---------------------------------------------------------------- mallas (SSM3)
def read_ssm3(path):
    b = open(path, 'rb').read()
    if b[:4] != b'SSM3':
        raise SystemExit('%s: no es SSM3' % path)
    n = struct.unpack_from('<I', b, 4)[0]
    offs = struct.unpack_from('<%dI' % n, b, 8)
    if any(o & FLAG for o in offs):
        raise SystemExit('%s ya pasado por dedupe.py: usa una copia nueva de data/' % path)
    srt = sorted(set(offs)) + [len(b)]
    ents = []
    for o in offs:
        end = srt[srt.index(o) + 1]   # como ssm3_index en data.c: hasta la siguiente (o el final)
        ents.append((o, b[o:end]))
    return ents


def write_ssm3(path, ents, pooled):
    n = len(ents)
    out = bytearray(b'SSM3') + struct.pack('<I', n) + b'\0' * (4 * n)
    offs = []
    for o, blob in ents:
        po = pooled.get(hashlib.sha1(blob).digest())
        if po is not None:
            align(out, 4)
            offs.append(len(out) | FLAG)
            out += b'POOL' + struct.pack('<II', po, len(blob))
        else:
            align(out, 64, o % 64)   # mesh_read la deja en la RAM con la misma alineacion que en el archivo
            offs.append(len(out))
            out += blob
    struct.pack_into('<%dI' % n, out, 8, *offs)
    open(path, 'wb').write(out)


def pool_entries(per_dir, key_of):
    """per_dir: {dir: [entrada]} -> {sha1: entrada} de las que estan en dos carpetas o mas"""
    seen = {}
    first = {}
    for d, ents in per_dir.items():
        for e in ents:
            k = key_of(e)
            if k is None:
                continue
            seen.setdefault(k, set()).add(d)
            first.setdefault(k, e)
    return {k: first[k] for k, ds in seen.items() if len(ds) > 1}


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    root = sys.argv[1].rstrip('/')
    game = os.path.dirname(os.path.abspath(root))   # la carpeta del juego: las rutas de los .ref van desde ahi
    dirs = map_dirs(root)
    if not dirs:
        raise SystemExit('%s: no hay mapas (world.bin)' % root)
    for f in ('pool_tex.bin', 'pool_mesh.bin'):
        if os.path.exists(os.path.join(root, f)):
            raise SystemExit('%s ya pasado por dedupe.py: usa una copia nueva de data/' % root)

    def size():
        t = 0
        for dp, _, fs in os.walk(root):
            t += sum(os.path.getsize(os.path.join(dp, f)) for f in fs)
        return t
    before = size()

    # texturas
    tex = {d: read_sst1(os.path.join(d, 'tex.bin')) for d in dirs if os.path.isfile(os.path.join(d, 'tex.bin'))}
    common = pool_entries(tex, lambda e: hashlib.sha1(e[1]).digest() if e[1] else None)
    pool = bytearray(b'SSTP')
    pos = {}
    for k, (hdr, payload) in common.items():
        align(pool, 64)
        pos[k] = len(pool)
        pool += payload
    open(os.path.join(root, 'pool_tex.bin'), 'wb').write(pool)
    for d, ents in tex.items():
        write_sst1(os.path.join(d, 'tex.bin'), ents, pos)
    print('  texturas: %d comunes (%d KB) en pool_tex.bin' % (len(common), len(pool) // 1024))

    # mallas
    mesh = {d: read_ssm3(os.path.join(d, 'mesh.bin')) for d in dirs if os.path.isfile(os.path.join(d, 'mesh.bin'))}
    common = pool_entries(mesh, lambda e: hashlib.sha1(e[1]).digest())
    pool = bytearray(b'SSMP')
    pos = {}
    for k, (o, blob) in common.items():
        align(pool, 64, o % 64)
        pos[k] = len(pool)
        pool += blob
    open(os.path.join(root, 'pool_mesh.bin'), 'wb').write(pool)
    for d, ents in mesh.items():
        write_ssm3(os.path.join(d, 'mesh.bin'), ents, pos)
    print('  mallas: %d comunes (%d KB) en pool_mesh.bin' % (len(common), len(pool) // 1024))

    # archivos enteros iguales
    nref = 0
    for fn in ('anim.bin', 'sfx.bin', 'sfxbig.bin'):
        keep = {}
        for d in dirs:
            p = os.path.join(d, fn)
            if not os.path.isfile(p):
                continue
            h = hashlib.sha1(open(p, 'rb').read()).digest()
            if h in keep:
                rel = os.path.relpath(keep[h], game).replace(os.sep, '/')
                os.remove(p)
                with open(p + '.ref', 'w') as f:
                    f.write(rel)
                nref += 1
            else:
                keep[h] = p
    print('  archivos repetidos cambiados por .ref: %d' % nref)
    after = size()
    print('  data: %.1f MB -> %.1f MB' % (before / 1048576, after / 1048576))


if __name__ == '__main__':
    main()
