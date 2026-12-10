# What renders a sidebar's or the grid's print, as one hash (the Mac's
# build.sh render_fingerprint): the engine's sources and kernels, the metering
# and the film and paper packs. Run by the build whenever one of them changes;
# writes OUT only when the hash has changed, so nothing is compiled again
# for nothing. LIST holds the files, one a line, each hashed with its name
# (not its folder), so the PC's build and the Mac's agree.
file(STRINGS "${LIST}" files)
list(SORT files)
set(all "")
foreach(f IN LISTS files)
    get_filename_component(name "${f}" NAME)
    file(SHA256 "${f}" hash)
    string(APPEND all "${name} ${hash}\n")
endforeach()
string(SHA256 fingerprint "${all}")
string(SUBSTRING "${fingerprint}" 0 16 fingerprint)
set(text "// Made by cmake/RenderFingerprint.cmake: what renders a print, as one hash.\n#pragma once\ninline constexpr const char kRenderFingerprint[] = \"${fingerprint}\";\n")
if(EXISTS "${OUT}")
    file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
    file(WRITE "${OUT}" "${text}")
endif()
