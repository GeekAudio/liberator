# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# add_gfx1200_shim.py <mesa/src/amd/common/amdgpu_devices.c>: adds a SYNTHETIC "gfx1200" (Navi 44, RX 9060 XT)
# entry to Mesa's drm-shim device table, so RADV's gfx1200 path can create a device and compile a pipeline offline.
#
# Mesa ships a gfx1201 (Navi 48) entry captured from a real card and none for gfx1200. This copies the gfx1201 entry
# and changes only what identifies Navi 44 to RADV and what its published configuration differs in: the device id
# (0x7590), the external revision (0x41: Mesa's GFX1200 range is 0x40-0x4F, amdgpu_asic_addr.h), two shader engines
# and 32 CUs, 8 render backends, a 128-bit memory bus, and half the L2 and Infinity Cache. GB_ADDR_CONFIG and the
# firmware versions stay Navi 48's. It is not a capture; a real amdgpu_info dump from a Navi 44 replaces it.
#
# Every edit is anchored on an exact string that must occur once in the gfx1201 entry; the file is not touched if any
# anchor is missing. Running it twice is refused (the gfx1200 entry is already there).
import pathlib
import sys

p = pathlib.Path(sys.argv[1])
s = p.read_text()
assert '.name = "gfx1200"' not in s, "a gfx1200 entry is already present"
start = s.index('   {\n      .name = "gfx1201",\n')
end = s.index("\n   },\n", start) + len("\n   },\n")
block = s[start:end]

EDITS = [
    ('.name = "gfx1201",', '.name = "gfx1200",'),
    (".radeon_family = CHIP_GFX1201,", ".radeon_family = CHIP_GFX1200,"),
    (".device_id = 0x7550,", ".device_id = 0x7590,"),
    (".external_rev = 0x51,", ".external_rev = 0x41,"),
    (".num_shader_engines = 4,", ".num_shader_engines = 2,"),
    (".cu_active_number = 64,", ".cu_active_number = 32,"),
    ("""         .cu_bitmap = {
            { 0xff, 0xff, 0x0, 0x0, },
            { 0xff, 0xff, 0x0, 0x0, },
            { 0xff, 0xff, 0x0, 0x0, },
            { 0xff, 0xff, 0x0, 0x0, },
         },""", """         .cu_bitmap = {
            { 0xff, 0xff, 0x0, 0x0, },
            { 0xff, 0xff, 0x0, 0x0, },
            { 0x0, 0x0, 0x0, 0x0, },
            { 0x0, 0x0, 0x0, 0x0, },
         },"""),
    (".enabled_rb_pipes_mask = 0xffff,", ".enabled_rb_pipes_mask = 0xff,"),
    (".num_rb_pipes = 16,", ".num_rb_pipes = 8,"),
    (".vram_bit_width = 256,", ".vram_bit_width = 128,"),
    (".num_tcc_blocks = 32,", ".num_tcc_blocks = 16,"),
    (".gl2c_cache_size = 8192,", ".gl2c_cache_size = 4096,"),
    (".mall_size = UINT64_C(67108864),", ".mall_size = UINT64_C(33554432),"),
]
for old, new in EDITS:
    assert block.count(old) == 1, (old[:60], block.count(old))
    block = block.replace(old, new)

s = s[:end] + block + s[end:]
p.write_text(s)
print("gfx1200 (synthetic, from the gfx1201 capture) added to", p)
