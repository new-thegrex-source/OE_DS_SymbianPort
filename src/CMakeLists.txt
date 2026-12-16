add_library(oecore STATIC bar.c pmd.c moddata.c)
target_include_directories(oecore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(oecore PUBLIC PkgConfig::ZLIB PkgConfig::LIBAV)

add_executable(oetool tools/oetool.c)
target_link_libraries(oetool PRIVATE oecore)

# The game: engine sources in game/, the SDL host in main.c + platform_sdl.c.
file(GLOB OE_GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/game/*.c)
add_executable(oe main.c nds.c ds_gpu.c platform_sdl.c oe_zip.c oe_lang.c ${OE_GAME_SOURCES})
target_include_directories(oe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/game)
find_package(OpenGL REQUIRED)
target_link_libraries(oe PRIVATE oecore PkgConfig::SDL2 OpenGL::GL m)
option(OE_WAV_AUDIO "Use the S60 sound.zip loader on the SDL host" ON)
if(OE_WAV_AUDIO)
    target_compile_definitions(oe PRIVATE OE_WAV_AUDIO)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
	# The original is ARM code relying on two's-complement wraparound in its fixed-point math.
	# Plain `char` is unsigned, as in the ARM ABI the original was built for (UI strings contain glyph bytes
	# >= 0x80). Struct fields the original reads with ldrsb are explicitly int8_t (`schar` in structs.txt).
	target_compile_options(oe PRIVATE -fwrapv -funsigned-char -Wall -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function)
endif()

if(OE_SANITIZE)
	foreach(t oecore oetool oe)
		target_compile_options(${t} PRIVATE -fsanitize=address,undefined -fno-sanitize=shift-base -fno-omit-frame-pointer)
		target_link_options(${t} PRIVATE -fsanitize=address,undefined)
	endforeach()
endif()
