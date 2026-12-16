OEDS requires the English Orcs & Elves DS cartridge dump rom.nds (YOEE, 16777216 bytes)
and the matching BREW resources for menus, HUD and shared tables. See ../SYMBIAN.md.

Required (both from the same BREW package: EN, Electronic Arts, version 1.0.49 for the
Motorola V325, "1.0.49.en.mtv325" in its .mif):
  orcsandelves.bar   resources: maps, textures, sprites, text, sounds, music
                     (2099797 bytes, CRC32 063544a5)
  orcsandelves.mod   the original program; the engine reads game tables from it
                     (198280 bytes, CRC32 ac062b45)

Other builds (for example 1.0.50 for the Kyocera KX1, a 4-bit/MIDI low-end build) use a
different engine variant and are not supported.

Only the local build uses these files. Keep them and your resulting SISX private.
