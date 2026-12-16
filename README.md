# OE_DS_SymbianPort

Experimental Symbian port of Orcs & Elves DS for the Nokia N95 and other S60 3rd Edition devices with OpenGL ES 1.x. Based on the [OE BREW port](https://github.com/new-thegrex-source/OE_BREW_SymbianPort) and [DS reverse engineering](https://github.com/new-thegrex-source/Orcs-ElvesDS_Revsese).

[Сборка, управление и проверки на русском](SYMBIAN.md)

The engine loads the DS campaign from the US cartridge dump, renders the DS geometry with OpenGL ES and uses the BREW menus, soft keys and HUD. It includes a gallery, three independent save slots, orientation changes, HUD scaling and an optional Russian text path. The default local S60 packaging recipe expects the Russian resources.

## Local build

Supply your own data. Keep game files, translations, generated headers, installers, certificates and private keys outside Git.

1. Place the USA YOEE dump at `gamedata/rom.nds` and the matching OE BREW 1.0.49 files at `gamedata/orcsandelves.bar` and `gamedata/orcsandelves.mod`.
2. Run the audio and language converters in [SYMBIAN.md](SYMBIAN.md). The optional translation uses a local BREW ru-atlas-v1 PK3 and the RU_V6 cartridge translation. The converters leave the original ROM intact.
3. For Symbian use the S60 3rd Edition FP1 SDK, GCCE, Perl, Python 3 and OpenSSL. Run `tools/build_s60.ps1` with `-Sdk`, `-Certificate` and `-Key`. The script prompts for the signing passphrase. The installer it creates contains local game files and should remain private.
4. For desktop testing use CMake 3.25+, Python 3, pkg-config, SDL2, OpenGL, zlib, libavcodec and libavutil. Run `cmake -S . -B build` and `cmake --build build`. Place the two generated ZIP files with the three game files and run `build/src/oe --data gamedata`. Both build systems generate two small lookup tables from the local ROM in the ignored build directory.

The SDL tests cover loading, menus, gallery, save slots, scripted transitions and the early campaign. Full playthrough and performance on physical S60 hardware remain unverified.

## License and credits

The engine and tools are distributed under [GPL version 3](LICENSE). The code builds on the original oe-re reimplementation, the OE and OEII Symbian platform layer and the desktop OEDS engine. Thanks to Erick194 for the DoomRPG-RE, DoomIIRPG-RE, WolfensteinRPG-RE projects and Orcs & Elves asset extractors, and to the BREW homebrew community for its documentation.

Game content and trademarks belong to their respective owners, including Electronic Arts, id Software and Fountainhead Entertainment. This is an independent project. No game files are distributed in this repository.
