"""Resolve Telegram Desktop's private UI ABI. No network or profile access."""
import hashlib
import lzma
import io
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from elftools.elf.elffile import ELFFile

# Small ABI-sensitive methods from the tested Linux x86_64 7.5.4 build.
# Reject changes to layouts, calling conventions or flag semantics, not relocation.
METHODS = {
    'DATA': ('_ZNK11HistoryView7Element4dataEv', '92863f01a5eae565'),
    'HISTORY': ('_ZNK11HistoryItem7historyEv', '75573304c8042a5b'),
    'AUTHOR': ('_ZNK11HistoryItem6authorEv', 'cc3c31dc8173ce54'),
    'AS_USER': ('_ZNK8PeerData6asUserEv', 'cd9965a5bdd6d8c1'),
    'AS_CHAT': ('_ZNK8PeerData6asChatEv', '246afa05512f44ef'),
    'MEGAGROUP': ('_ZNK8PeerData11isMegagroupEv', 'b490885c8d7165e7'),
    'USERNAME': ('_ZNK8PeerData8usernameEv', '058becaf84a1e5d8'),
    'DESTROY': ('_ZN7QStringD2Ev', '5ed575bf530931e2'),
    'HIDDEN': ('_ZNK11HistoryView7Element8isHiddenEv', 'f3b1699b64060071'),
    'COUNT': ('_ZN11HistoryView7Element16countCurrentSizeEi', '5ccb0680f431a33c'),
    'SIZE': ('_ZN11HistoryView7Message23performCountCurrentSizeEi', '66d2af8950d867ac'),
    'HEIGHT': ('_ZN11HistoryView7Message22resizeContentGetHeightEi', None),
    'DRAW': ('_ZNK11HistoryView7Message4drawER8QPainterN2Ui16ChatPaintContextE', None),
}


def require(ok, label):
    if not ok:
        raise ValueError(f'несовместимая сборка: {label}')


def symbols(elf):
    section = elf.get_section_by_name('.gnu_debugdata')
    require(section, 'нет .gnu_debugdata')
    wanted = {name.encode(): key for key, (name, _) in METHODS.items()}
    found = {}
    with tempfile.TemporaryDirectory() as work:
        mini = Path(work) / 'mini.elf'
        with mini.open('wb') as dst, lzma.open(io.BytesIO(section.data()), 'rb') as src:
            shutil.copyfileobj(src, dst, 1 << 20)
        with subprocess.Popen(['nm', '-S', '-p', mini], stdout=subprocess.PIPE) as nm:
            for line in nm.stdout:
                parts = line.split()
                if len(parts) != 4 or parts[3] not in wanted:
                    continue
                key = wanted[parts[3]]
                require(key not in found and parts[2] in (b't', b'T'), key)
                found[key] = (int(parts[0], 16), int(parts[1], 16))
        require(nm.returncode == 0, 'nm')
    require(found.keys() == METHODS.keys(), ', '.join(METHODS.keys() - found.keys()))
    return found


def build_note(elf):
    section = elf.get_section_by_name('.note.gnu.build-id')
    require(section and elf['e_machine'] == 'EM_X86_64' and elf['e_type'] == 'ET_DYN', 'ELF')
    note = section.data()
    require(len(note) == 36 and note[12:16] == b'GNU\0', 'Build ID')
    return note


def generate(binary, expected, header):
    with open(binary, 'rb') as f:
        elf = ELFFile(f)
        note = build_note(elf)
        require(note.hex() == expected, 'клиент обновился во время проверки')
        methods = symbols(elf)
        addr = {key: pair[0] for key, pair in methods.items()}
        text = elf.get_section_by_name('.text')
        for key, (address, length) in methods.items():
            pos = address - text['sh_addr']
            require(0 <= pos and pos + length <= text['sh_size'], key)
            f.seek(text['sh_offset'] + pos)
            code = f.read(length)
            if key == 'DESTROY':
                code = code[:-4]  # terminal relative jump to Qt deallocator
            elif key == 'SIZE':
                require(address + 20 + struct.unpack_from('<i', code, 16)[0] == addr['HEIGHT'], key)
                code = code[:16] + code[20:]
            elif key == 'HEIGHT':
                require(bytes.fromhex('f687f8000000400f85') in code[:96], key)
            elif key == 'DRAW':
                require(bytes.fromhex('0fb783f80000006683e040') in code[:2048], key)
            fingerprint = METHODS[key][1]
            if fingerprint:
                require(hashlib.sha256(code).hexdigest().startswith(fingerprint), key)

        # Relocations identify the Message vtable independently of the load address.
        targets = {addr[k] for k in ('SIZE', 'COUNT', 'DRAW', 'HIDDEN')}
        relocs = {slot: dest for slot, kind, dest in struct.iter_unpack(
            '<QQq', elf.get_section_by_name('.rela.dyn').data()) if kind == 8 and dest in targets}
        slots = [slot for slot, dest in relocs.items() if dest == addr['SIZE']]
        require(len(slots) == 1, 'неоднозначная таблица Message')
        table = slots[0] - 0x220
        for offset, key in [(0x18, 'COUNT'), (0x50, 'HIDDEN'), (0x58, 'DRAW')]:
            require(relocs.get(table + offset) == addr[key], key + ' vtable')
        require(any(s['p_type'] == 'PT_GNU_RELRO' and s['p_vaddr'] <= table and
                    slots[0] + 8 <= s['p_vaddr'] + s['p_memsz'] for s in elf.iter_segments()), 'RELRO')
    addr.update(SIZE_SLOT=slots[0], TABLE=table, HISTORY_PEER=0x348, FLAGS=0xf8, HIDDEN_BIT=0x40)
    header.write_text('#define BUILD_NOTE {' + ','.join(map(str, note)) + '}\n' +
                      ''.join(f'#define {k} {v:#x}\n' for k, v in addr.items()))
