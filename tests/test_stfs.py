"""Tests for the Xbox 360 save tools (hub/stfs.py) using small packages built here."""
import hashlib
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "hub"))
import stfs  # noqa: E402


def build_package(files, profile="E000012345678901", console="0011223344", male=False, title=0x4D5307E6):
    """A minimal CON save: file table in block 0, each file in consecutive blocks after it."""
    header_size = 0x971A
    first_table = 0xA000
    sep = 0 if male else 1
    data = bytearray(first_table)
    data[:4] = b"CON "
    struct.pack_into(">I", data, stfs.OFF_HEADER_SIZE, header_size)
    struct.pack_into(">I", data, stfs.OFF_TITLE_ID, title)
    data[stfs.OFF_CONSOLE_ID:stfs.OFF_CONSOLE_ID + 5] = bytes.fromhex(console)
    data[stfs.OFF_PROFILE_ID:stfs.OFF_PROFILE_ID + 8] = bytes.fromhex(profile)
    name = "Halo 3 Campaign".encode("utf-16-be")
    data[stfs.OFF_DISPLAY_NAME:stfs.OFF_DISPLAY_NAME + len(name)] = name
    title = "Halo 3".encode("utf-16-be")
    data[stfs.OFF_TITLE_NAME:stfs.OFF_TITLE_NAME + len(title)] = title

    # lay out blocks
    table, blocks, nxt = bytearray(), [], 1
    for fname, content in files:
        count = max(1, (len(content) + 0xFFF) // 0x1000)
        e = bytearray(0x40)
        e[:len(fname)] = fname.encode()
        e[0x28] = len(fname) | 0x40
        e[0x29:0x2C] = count.to_bytes(3, "little")
        e[0x2C:0x2F] = count.to_bytes(3, "little")
        e[0x2F:0x32] = nxt.to_bytes(3, "little")
        e[0x32:0x34] = b"\xff\xff"
        struct.pack_into(">I", e, 0x34, len(content))
        table += e
        for i in range(count):
            blocks.append(content[i * 0x1000:(i + 1) * 0x1000].ljust(0x1000, b"\0"))
        nxt += count
    all_blocks = [bytes(table.ljust(0x1000, b"\0"))] + blocks
    total = len(all_blocks)
    v = stfs.OFF_VOLUME
    data[v] = 0x24
    data[v + 2] = sep
    struct.pack_into("<H", data, v + 3, 1)          # file table: 1 block
    data[v + 5:v + 8] = (0).to_bytes(3, "little")    # starting at block 0
    struct.pack_into(">I", data, v + 0x1C, total)

    # level-0 hash table (and a second copy for "male" packages), then the data blocks
    hash_table = bytearray(0x1000)
    for n, b in enumerate(all_blocks):
        off = n * 0x18
        hash_table[off:off + 20] = hashlib.sha1(b).digest()
        hash_table[off + 0x14] = 0x80
        hash_table[off + 0x15:off + 0x18] = (0xFFFFFF if n == 0 else n + 1).to_bytes(3, "big")
    tables = bytes(hash_table) * (2 if male else 1)
    data += tables
    for b in all_blocks:
        data += b
    data[v + 8:v + 0x1C] = hashlib.sha1(hash_table).digest()
    data[stfs.OFF_HEADER_HASH:stfs.OFF_HEADER_HASH + 20] = hashlib.sha1(bytes(data[0x344:first_table])).digest()
    return bytes(data)


class StfsTest(unittest.TestCase):
    def setUp(self):
        self.big = bytes(range(256)) * 40          # 10 KB: spans 3 blocks
        self.pkg = build_package([("savegame.dat", b"hello halo"), ("profile.bin", self.big)])

    def test_reads_header(self):
        p = stfs.Package(self.pkg)
        self.assertEqual(p.title_id, "4D5307E6")
        self.assertEqual(p.profile_id, "E000012345678901")
        self.assertEqual(p.console_id, "0011223344")
        self.assertEqual(p.display_name, "Halo 3 Campaign")
        self.assertEqual(p.title_name, "Halo 3")
        self.assertTrue(p.header_hash_ok())

    def test_lists_and_extracts_files(self):
        p = stfs.Package(self.pkg)
        self.assertEqual([(f["path"], f["size"]) for f in p.files()],
                         [("savegame.dat", 10), ("profile.bin", len(self.big))])
        self.assertEqual(p.extract("savegame.dat"), b"hello halo")
        self.assertEqual(p.extract("profile.bin"), self.big)
        with self.assertRaises(stfs.StfsError):
            p.extract("nope")

    def test_male_package(self):
        p = stfs.Package(build_package([("a.bin", b"abc")], male=True))
        self.assertEqual(p.extract("a.bin"), b"abc")

    def test_make_it_mine(self):
        out = stfs.Package(self.pkg).set_owner(profile_id="E0000AAAABBBBCCC", console_id="FFEEDDCCBB")
        p = stfs.Package(out)
        self.assertEqual(p.profile_id, "E0000AAAABBBBCCC")
        self.assertEqual(p.console_id, "FFEEDDCCBB")
        self.assertTrue(p.header_hash_ok())
        self.assertEqual(p.extract("profile.bin"), self.big)       # contents untouched
        self.assertEqual(out[0xA000:], self.pkg[0xA000:])          # only the header changed
        with self.assertRaises(stfs.StfsError):
            stfs.Package(self.pkg).set_owner(profile_id="1234")

    def test_rejects_other_files(self):
        with self.assertRaises(stfs.StfsError):
            stfs.Package(b"not a save" * 5000)


if __name__ == "__main__":
    unittest.main()
