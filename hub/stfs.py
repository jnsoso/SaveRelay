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
