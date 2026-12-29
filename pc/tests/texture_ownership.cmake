# The console's texture and palette memory (PcGx.textures, PcGx.palettes) belongs to the game. Only the SDK layer that
# stands in for the hardware writes it, and only the renderers read it. The port's own text and pictures live in
# PcUiTextures (ui_draw.h). A new file that names the game's memory has to be looked at and added here by hand.
cmake_policy(SET CMP0057 NEW)
set(allowed
    sdk/bg.c sdk/display.c sdk/gx.c         # the hardware's own loads, clears and captures
    gx_frame.c                              # sends both to the GPU
    ball_throw/sprite.c                     # reads the thrown-at Pokémon's pixels, to turn it to light
    battle_world/capture.c                  # copies them, to keep a field map's textures through a battle
    fence_depth.c                           # reads a fence's picture, to find its posts and rails
    dex_media.c                             # reads a model's texels to trace its outline
    field_stairs.c                          # reads a stair's picture, to find where a painted step begins
    boot_scene.c)                           # POKEBW2_TEST_TEXTURE_GUARD compares them before and after drawing
file(GLOB_RECURSE sources RELATIVE ${PC_DIR} ${PC_DIR}/*.c ${PC_DIR}/*.h)
set(offenders "")
foreach(source ${sources})
    if(source MATCHES "^tests/" OR source MATCHES "^build" OR source IN_LIST allowed)
        continue()
    endif()
    file(READ ${PC_DIR}/${source} text)
    if(text MATCHES "PcGx\\.(textures|palettes)")
        list(APPEND offenders ${source})
    endif()
endforeach()
if(offenders)
    message(FATAL_ERROR "These files touch the game's texture or palette memory: ${offenders}")
endif()
