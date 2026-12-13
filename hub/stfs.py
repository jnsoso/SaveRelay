"""Read Xbox 360 save packages (STFS "CON" files) and move them to another profile.

What this does, Horizon-style:
  * list the files inside a save and pull one out
  * "make it mine": put your profile ID (and optionally console/device ID) in the
    save's header and fix the header checksum, so a save from someone else loads on
    your console

What it deliberately does not do: re-sign packages with Microsoft's keys. Modded
consoles (RGH/JTAG, e.g. with Aurora) don't check that signature for saves, so the
fixed-up save loads there. A stock console would reject it.

Layout references: free60.org "STFS" and the open-source Velocity/XboxInternals code.
"""
import hashlib
import struct

MAGICS = (b"CON ", b"LIVE", b"PIRS")

# header fields (metadata version 1/2 share these)
OFF_HEADER_HASH = 0x32C
OFF_HEADER_SIZE = 0x340
OFF_TITLE_ID = 0x360
OFF_CONSOLE_ID = 0x36C      # 5 bytes
OFF_PROFILE_ID = 0x371      # 8 bytes
OFF_VOLUME = 0x379          # 0x24-byte STFS volume descriptor
OFF_DEVICE_ID = 0x3FD       # 20 bytes
OFF_DISPLAY_NAME = 0x411
OFF_TITLE_NAME = 0x1691

ENTRIES_PER_TABLE = 0xAA
BLOCK = 0x1000


class StfsError(ValueError):
    pass


def _u16(data, off, n):
    return data[off:off + n].decode("utf-16-be", "ignore").split("\x00")[0].strip()


def _int24_le(b):
    return b[0] | (b[1] << 8) | (b[2] << 16)


class Package:
    def __init__(self, data):
        if len(data) < 0xA000 or data[:4] not in MAGICS:
            raise StfsError("not an Xbox 360 save package")
        self.data = bytearray(data)
        self.header_size = struct.unpack_from(">I", data, OFF_HEADER_SIZE)[0]
        v = OFF_VOLUME
        self.block_separation = data[v + 2]
        self.file_table_blocks = struct.unpack_from("<H", data, v + 3)[0]
        self.file_table_start = _int24_le(data[v + 5:v + 8])
        self.allocated = struct.unpack_from(">I", data, v + 0x1C)[0]
        # "female" packages keep one copy of each hash table, "male" ones two
        self.sex = (~self.block_separation) & 1
        self.step = (0xAB, 0x718F) if self.sex == 0 else (0xAC, 0x723A)
        self.first_table = (self.header_size + 0xFFF) & ~0xFFF
        if self.allocated <= ENTRIES_PER_TABLE:
            self.top_level = 0
        elif self.allocated <= ENTRIES_PER_TABLE ** 2:
            self.top_level = 1
        else:
            self.top_level = 2

    # ------------------------------------------------------------ info
    @property
    def magic(self):
        return bytes(self.data[:4]).decode().strip()

    @property
    def title_id(self):
        return "%08X" % struct.unpack_from(">I", self.data, OFF_TITLE_ID)[0]

    @property
    def profile_id(self):
        return bytes(self.data[OFF_PROFILE_ID:OFF_PROFILE_ID + 8]).hex().upper()

    @property
    def console_id(self):
        return bytes(self.data[OFF_CONSOLE_ID:OFF_CONSOLE_ID + 5]).hex().upper()

    @property
    def device_id(self):
        return bytes(self.data[OFF_DEVICE_ID:OFF_DEVICE_ID + 20]).hex().upper()

    @property
    def display_name(self):
        return _u16(self.data, OFF_DISPLAY_NAME, 0x80)

    @property
    def title_name(self):
        return _u16(self.data, OFF_TITLE_NAME, 0x80)

    def header_hash_ok(self):
        return bytes(self.data[OFF_HEADER_HASH:OFF_HEADER_HASH + 20]) == self._header_hash()

    # ------------------------------------------------------------ blocks
    def _backing_block(self, n):
        sex = self.sex
        r = (((n + 0xAA) // 0xAA) << sex) + n
        if n < 0xAA:
            return r
        if n < 0x70E4:
            return r + (((n + 0x70E4) // 0x70E4) << sex)
        return (1 << sex) + r + (((n + 0x70E4) // 0x70E4) << sex)

    def _block_offset(self, n):
        return (self._backing_block(n) << 12) + self.first_table

    def _level0_table(self, n):
        sex = self.sex
        if n < 0xAA:
            return 0
        num = (n // 0xAA) * self.step[0] + (((n // 0x70E4) + 1) << sex)
        return num if n // 0x70E4 == 0 else num + (1 << sex)

    def _table_offset(self, backing, active_second):
        return (backing << 12) + self.first_table + (BLOCK if (self.sex == 1 and active_second) else 0)

    def _active_level0(self, n):
        """Address of the hash entry for data block n (in the active table copy)."""
        backing = self._level0_table(n)
        second = False
        if self.sex == 1:
            if self.top_level == 0:
                second = bool(self.block_separation & 2)
            else:
                # the level-1 entry pointing at this table says which copy is active
                parent = self._active_level1(n)
                second = bool(self.data[parent + 0x14] & 0x40)
        return self._table_offset(backing, second) + (n % 0xAA) * 0x18

    def _active_level1(self, n):
        sex = self.sex
        backing = self.step[0] if n < 0x70E4 else (1 << sex) + (n // 0x70E4) * self.step[1]
        second = bool(self.block_separation & 2) if self.top_level == 1 else False
        if self.top_level == 2 and self.sex == 1:
            top = self._table_offset(self.step[1], bool(self.block_separation & 2)) + (n // 0x70E4) * 0x18
            second = bool(self.data[top + 0x14] & 0x40)
        return self._table_offset(backing, second) + ((n // 0xAA) % 0xAA) * 0x18

    def _next_block(self, n):
        e = self._active_level0(n)
        return int.from_bytes(self.data[e + 0x15:e + 0x18], "big")

    def _read_block(self, n):
        off = self._block_offset(n)
        if off + BLOCK > len(self.data):
            return bytes(self.data[off:]).ljust(BLOCK, b"\0")
        return bytes(self.data[off:off + BLOCK])

    # ------------------------------------------------------------ files
    def files(self):
        """Files inside the save: list of dicts (path, size, start, blocks, consecutive, dir)."""
        raw = b""
        n = self.file_table_start
        for _ in range(self.file_table_blocks):
            raw += self._read_block(n)
            n = self._next_block(n)
        entries = []
        for i in range(0, len(raw), 0x40):
            e = raw[i:i + 0x40]
            if e[:1] == b"\0" or len(e) < 0x40:
                break
            flags = e[0x28]
            entries.append({
                "name": e[:flags & 0x3F].decode("ascii", "replace"),
                "dir": bool(flags & 0x80),
                "consecutive": bool(flags & 0x40),
                "blocks": _int24_le(e[0x29:0x2C]),
                "start": _int24_le(e[0x2F:0x32]),
                "parent": struct.unpack(">h", e[0x32:0x34])[0],
                "size": struct.unpack(">I", e[0x34:0x38])[0],
                "index": len(entries),
            })
        for e in entries:                       # full paths
            parts, p, guard = [e["name"]], e["parent"], 0
            while p != -1 and 0 <= p < len(entries) and guard < 32:
                parts.insert(0, entries[p]["name"])
                p, guard = entries[p]["parent"], guard + 1
            e["path"] = "/".join(parts)
        return entries

    def extract(self, path):
        for e in self.files():
            if e["path"] == path and not e["dir"]:
                out, n, left = bytearray(), e["start"], e["size"]
                for i in range(e["blocks"]):
                    if left <= 0:
                        break
                    out += self._read_block(n)[:min(left, BLOCK)]
                    left -= BLOCK
                    n = n + 1 if e["consecutive"] else self._next_block(n)
                return bytes(out[:e["size"]])
        raise StfsError(f"no file named {path} in this save")

    # ------------------------------------------------------------ make it mine
    def _header_hash(self):
        return hashlib.sha1(bytes(self.data[0x344:self.first_table])).digest()

    def set_owner(self, profile_id=None, console_id=None, device_id=None):
        """Put new IDs in the header and fix its checksum. Returns the new package bytes."""
        def put(off, hexstr, size, what):
            b = bytes.fromhex(hexstr)
            if len(b) != size:
                raise StfsError(f"{what} must be {size * 2} hex digits")
            self.data[off:off + size] = b
        if profile_id:
            put(OFF_PROFILE_ID, profile_id, 8, "profile ID")
        if console_id:
            put(OFF_CONSOLE_ID, console_id, 5, "console ID")
        if device_id:
            put(OFF_DEVICE_ID, device_id, 20, "device ID")
        self.data[OFF_HEADER_HASH:OFF_HEADER_HASH + 20] = self._header_hash()
        return bytes(self.data)


def is_package(data):
    return len(data) >= 0xA000 and data[:4] in MAGICS


# ------------------------------------------------------------ build a package

OFF_CONTENT_TYPE = 0x344
OFF_METADATA_VERSION = 0x348
OFF_CONTENT_SIZE = 0x34C
OFF_LICENSES = 0x22C
CONTENT_SAVED_GAME = 0x00000001
MAX_BUILD_BLOCKS = ENTRIES_PER_TABLE      # one hash table: up to ~680 KB of save data


def _blank_header(title_id, profile_id, console_id, display_name):
    """A minimal CON save header, for when there's no 360 copy of this save to start from."""
    header_size = 0x971A
    first_table = (header_size + 0xFFF) & ~0xFFF
    h = bytearray(first_table)
    h[:4] = b"CON "
    h[OFF_LICENSES:OFF_LICENSES + 8] = b"\xff" * 8          # licensed to anyone
    struct.pack_into(">I", h, OFF_HEADER_SIZE, header_size)
    struct.pack_into(">I", h, OFF_CONTENT_TYPE, CONTENT_SAVED_GAME)
    struct.pack_into(">I", h, OFF_METADATA_VERSION, 2)
    struct.pack_into(">I", h, OFF_TITLE_ID, int(title_id, 16))
    if console_id:
        h[OFF_CONSOLE_ID:OFF_CONSOLE_ID + 5] = bytes.fromhex(console_id)
    if profile_id:
        h[OFF_PROFILE_ID:OFF_PROFILE_ID + 8] = bytes.fromhex(profile_id)
    name = (display_name or "Saved game")[:0x3F].encode("utf-16-be")
    h[OFF_DISPLAY_NAME:OFF_DISPLAY_NAME + len(name)] = name
    return h


def build(files, template=None, title_id=None, profile_id=None, console_id=None, display_name=None):
    """Make a save package holding `files` [(path, bytes)].

    With a template (the same save from the 360), its header is kept as it is - title,
    profile, console, names, picture - and only the files inside are replaced. Without one,
    a minimal header is made. The layout is the simple single-table kind; modded 360s don't
    check Microsoft's signature, only the checksums, which are all filled in here."""
    if template is not None:
        src = template if isinstance(template, Package) else Package(template)
        header = bytearray(src.data[:src.first_table])
        old = {f["path"]: f for f in src.files()}
        old_raw = {}
        n = src.file_table_start
        raw = b""
        for _ in range(src.file_table_blocks):
            raw += src._read_block(n)
            n = src._next_block(n)
        for f in old.values():                         # keep each file's timestamps
            old_raw[f["path"]] = raw[f["index"] * 0x40 + 0x38:f["index"] * 0x40 + 0x40]
    else:
        if not title_id:
            raise StfsError("need the game's title ID to make a new save")
        header = _blank_header(title_id, profile_id, console_id, display_name)
        old_raw = {}
    header_size = struct.unpack_from(">I", header, OFF_HEADER_SIZE)[0]
    first_table = (header_size + 0xFFF) & ~0xFFF
    header = header[:first_table].ljust(first_table, b"\0")

    # folders first (so files can point at them), then files
    files = sorted(((p.strip("/"), d) for p, d in files if p.strip("/")), key=lambda x: x[0])
    dirs = []
    for p, _ in files:
        parts = p.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            d = "/".join(parts[:i])
            if d not in dirs:
                dirs.append(d)
    entries = []                                       # (path, is_dir, data)
    index = {}
    for d in dirs:
        index[d] = len(entries)
        entries.append((d, True, b""))
    for p, data in files:
        index[p] = len(entries)
        entries.append((p, False, data))
    if not files:
        raise StfsError("no files to put in the save")
    for p, _, _ in entries:
        if len(p.split("/")[-1].encode("ascii", "replace")) > 0x28:
            raise StfsError(f"file name too long for a 360 save: {p}")

    table_blocks = max(1, (len(entries) * 0x40 + BLOCK - 1) // BLOCK)
    blocks, chains, nxt = [], {}, table_blocks
    for p, is_dir, data in entries:
        if is_dir:
            continue
        count = max(1, (len(data) + BLOCK - 1) // BLOCK)
        chains[p] = (nxt, count)
        for i in range(count):
            blocks.append(data[i * BLOCK:(i + 1) * BLOCK].ljust(BLOCK, b"\0"))
        nxt += count
    total = table_blocks + len(blocks)
    if total > MAX_BUILD_BLOCKS:
        raise StfsError(f"this save is too big to rebuild here ({total} blocks, the limit is {MAX_BUILD_BLOCKS})")

    table = bytearray(table_blocks * BLOCK)
    for i, (p, is_dir, data) in enumerate(entries):
        e = bytearray(0x40)
        name = p.split("/")[-1].encode("ascii", "replace")
        e[:len(name)] = name
        parent = p.rsplit("/", 1)[0] if "/" in p else None
        struct.pack_into(">h", e, 0x32, index[parent] if parent is not None else -1)
        if is_dir:
            e[0x28] = len(name) | 0x80
        else:
            start, count = chains[p]
            e[0x28] = len(name) | 0x40                 # consecutive blocks
            e[0x29:0x2C] = count.to_bytes(3, "little")
            e[0x2C:0x2F] = count.to_bytes(3, "little")
            e[0x2F:0x32] = start.to_bytes(3, "little")
            struct.pack_into(">I", e, 0x34, len(data))
        e[0x38:0x40] = old_raw.get(p, b"\0" * 8)
        table[i * 0x40:(i + 1) * 0x40] = e
    all_blocks = [bytes(table[i * BLOCK:(i + 1) * BLOCK]) for i in range(table_blocks)] + blocks

    hash_table = bytearray(BLOCK)
    ends = {table_blocks - 1} | {s + c - 1 for s, c in chains.values()}
    for n, b in enumerate(all_blocks):
        off = n * 0x18
        hash_table[off:off + 20] = hashlib.sha1(b).digest()
        hash_table[off + 0x14] = 0x80                  # in use
        hash_table[off + 0x15:off + 0x18] = (0xFFFFFF if n in ends else n + 1).to_bytes(3, "big")

    v = OFF_VOLUME
    header[v:v + 0x24] = b"\0" * 0x24
    header[v] = 0x24
    header[v + 2] = 1                                  # one copy of each hash table
    struct.pack_into("<H", header, v + 3, table_blocks)
    header[v + 5:v + 8] = (0).to_bytes(3, "little")
    header[v + 8:v + 0x1C] = hashlib.sha1(hash_table).digest()
    struct.pack_into(">I", header, v + 0x1C, total)
    struct.pack_into(">I", header, v + 0x20, 0)
    struct.pack_into(">Q", header, OFF_CONTENT_SIZE, total * BLOCK)
    if template is not None and profile_id:
        header[OFF_PROFILE_ID:OFF_PROFILE_ID + 8] = bytes.fromhex(profile_id)
    out = bytearray(header) + hash_table + b"".join(all_blocks)
    out[OFF_HEADER_HASH:OFF_HEADER_HASH + 20] = hashlib.sha1(bytes(out[0x344:first_table])).digest()
    return bytes(out)


def unpack(pkg):
    """Every file inside a package: [(path, bytes)]."""
    p = pkg if isinstance(pkg, Package) else Package(pkg)
    return [(f["path"], p.extract(f["path"])) for f in p.files() if not f["dir"]]
