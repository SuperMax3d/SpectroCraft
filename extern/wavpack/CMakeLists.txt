# WavPack 5.9.0 (David Bryant) - BSD 3-Clause, see README.md: the part that
# reads and writes .wv files (issue #304).
#
# Compiled optimised in every configuration, as src/videoscale: a Debug codec
# is several times slower on a long file, and the library shares nothing with
# the app that depends on these flags. They are directory-scoped.
if (MSVC)
    # /RTC1 forbids optimisation; the debug CRT (/MDd, _DEBUG) stays.
    string (REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
    string (REPLACE "/Od" "/O2" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
    string (REPLACE "/Ob0" "/Ob2" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
else()
    string (APPEND CMAKE_C_FLAGS_DEBUG " -O2")
endif()

add_library (wavpack STATIC
    src/common_utils.c
    src/decorr_utils.c
    src/entropy_utils.c
    src/extra1.c
    src/extra2.c
    src/open_utils.c
    src/pack.c
    src/pack_dns.c
    src/pack_floats.c
    src/pack_utils.c
    src/read_words.c
    src/tag_utils.c
    src/tags.c
    src/unpack.c
    src/unpack_floats.c
    src/unpack_seek.c
    src/unpack_utils.c
    src/write_words.c)
target_include_directories (wavpack SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties (wavpack PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
if (MSVC)
    target_compile_options (wavpack PRIVATE /W0)
    target_compile_definitions (wavpack PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
else()
    target_compile_options (wavpack PRIVATE -w)
    if (NOT APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Android")
        target_link_libraries (wavpack PUBLIC m)
    endif()
endif()
