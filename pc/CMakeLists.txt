cmake_minimum_required(VERSION 3.21)
project(pokebw2_pc VERSION 0.1.0 LANGUAGES C)
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE PC_HEADER_INPUTS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../generated/*.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/../res/text/*.txt
    ${CMAKE_CURRENT_SOURCE_DIR}/../res/*.json)
file(GLOB PC_GENERATOR_SCRIPTS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/text/*.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/data/*.py)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${PC_HEADER_INPUTS}
    ${PC_GENERATOR_SCRIPTS}
    ${CMAKE_CURRENT_SOURCE_DIR}/../configure.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/build/rom_blob.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/decomp/compile_all.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/data/gen_constants.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/text/pms_words.py
    ${CMAKE_CURRENT_SOURCE_DIR}/../tools/text/text_ids.py)
execute_process(
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/decomp/compile_all.py --generate-headers-only
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    RESULT_VARIABLE PC_HEADER_GENERATION_RESULT)
if(NOT PC_HEADER_GENERATION_RESULT EQUAL 0)
    message(FATAL_ERROR "Could not generate headers required by the PC build")
endif()
if(POLICY CMP0205)
    cmake_policy(SET CMP0205 NEW)
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The BW2 PC port requires a 64-bit toolchain (x86-64 or ARM64).")
endif()

find_package(SDL3 3.2 CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(RSVG REQUIRED IMPORTED_TARGET librsvg-2.0>=2.52)
foreach(font PixelOperator.ttf PixelOperator-Bold.ttf PixelOperatorHB8.ttf CC0-PixelOperator.txt)
    configure_file(assets/fonts/${font} assets/fonts/${font} COPYONLY)
endforeach()
find_program(GLSLC glslc REQUIRED)
# A build of a shader, as a header of its words. The renderer's fragment shaders share pc/shaders/*.glsl.
file(GLOB SHADER_PARTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl)
set(SHADER_HEADERS)
function(add_shader name source)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}.h
        COMMAND ${GLSLC} -mfmt=c -O ${ARGN} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${source} -o ${CMAKE_CURRENT_BINARY_DIR}/${name}.h
        DEPENDS shaders/${source} ${SHADER_PARTS} VERBATIM)
    set(SHADER_HEADERS ${SHADER_HEADERS} ${CMAKE_CURRENT_BINARY_DIR}/${name}.h PARENT_SCOPE)
endfunction()
add_shader(skin_vert skin.vert)
add_shader(skin_frag skin.frag)
add_shader(gx_vert gx_polygon.vert)
add_shader(gx_flat_frag gx_flat.frag)
add_shader(gx_sky_frag gx_sky.frag)
# The scene's polygons have builds of their own, by what they need (see gx_scene.frag)
add_shader(gx_scene_frag gx_scene.frag)
add_shader(gx_solid_frag gx_scene.frag -DSOLID)
add_shader(gx_cut_frag gx_scene.frag -DCUT_OUT)
add_shader(gx_distance_frag gx_scene.frag -DDISTANCE_DEPTH)
# The same two, reading the enlarged copies of texture_detail.c
add_shader(gx_detail_frag gx_scene.frag -DTEXTURE_DETAIL)
add_shader(gx_detail_distance_frag gx_scene.frag -DTEXTURE_DETAIL -DDISTANCE_DEPTH)

# Compile the recovered renderer directly. The native type vocabulary is selected before SDK headers.
file(GLOB NNS_G3D_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../lib/nnsys/src/g3d/*.c)
file(GLOB NNS_G2D_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../lib/nnsys/src/g2d/*.c)
file(GLOB NNS_GFD_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../lib/nnsys/src/gfd/*.c)
add_library(bw2_g3d STATIC ${NNS_G3D_SOURCES} ${NNS_G2D_SOURCES} ${NNS_GFD_SOURCES})
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/native-include)
foreach(header gfl system app constants field save pml battle demo struct_decls.h)
    file(CREATE_LINK ${CMAKE_CURRENT_SOURCE_DIR}/../include/${header}
        ${CMAKE_CURRENT_BINARY_DIR}/native-include/${header} SYMBOLIC COPY_ON_ERROR)
endforeach()
target_include_directories(bw2_g3d SYSTEM PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/native-include)
target_include_directories(bw2_g3d SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../build/include/generated)
target_sources(bw2_g3d PRIVATE
    ../lib/nitro/src/fx/fx.c ../lib/nitro/src/fx/fx_cp.c
    ../lib/nitro/src/fx/fx_mtx22.c
    ../lib/nitro/src/fx/fx_mtx33.c ../lib/nitro/src/fx/fx_mtx43.c matrix.c
    ../lib/nitro/src/fx/fx_mtx44.c ../lib/nitro/src/fx/fx_vec.c ../lib/nitro/src/fx/fx_sincos.c
    ../lib/nitro/src/gx/g3imm.c ../lib/nitro/src/gx/gx_bgcnt.c ../lib/nitro/src/gx/g2.c ../lib/nitro/src/gx/g3x.c
    ../lib/nitro/src/gx/gx.c
    ../src/gfl/arc_tool.c ../src/gfl/bg_sys.c ../src/gfl/areaman.c ../src/gfl/arc_util.c ../src/gfl/net.c
    ../src/gfl/calctool.c
    ../src/system/gf_font.c ../src/gfl/bmp.c ../src/gfl/bmp_win.c ../src/gfl/strbuf.c ../src/system/printsys.c
    ../src/gfl/msgdata.c
    ../src/gfl/g3d_system.c ../src/gfl/g3d_util.c ../src/gfl/g3d_camera.c ../src/gfl/g3d_light.c
    ../src/gfl/procsys.c ../src/gfl/fade.c ../src/gfl/gx_layers.c ../src/ov162/boot_screens.c
    ../src/gfl/tcb.c ../src/gfl/tcbl.c
    ../src/system/wipe.c ../src/system/wipe_sub.c ../src/system/wipe_wnd.c
    ../src/ov264/cdemo_main.c ../src/ov264/cdemo_script.c ../src/ov264/cdemo_control.c
    ../src/ov162/title.c ../src/gfl/clact.c ../src/gfl/clact_itcm.c ../src/system/ica_anime.c
    ../src/ov162/startmenu.c ../src/ov162/game_start.c ../src/ov162/delete_save.c ../src/ov253/mictest.c
    ../src/system/version.c
    ../src/gfl/vman.c ../src/gfl/net_handle.c
    ../src/system/snd_strm.c ../src/system/pm_voice.c ../src/system/perapvoice.c
    ../lib/nnsys/src/snd/snd_arc.c
    ../src/gfl/savedata.c ../src/gfl/backup_system.c ../src/gfl/backup_card.c
    ../src/gfl/gf_standard.c ../lib/nitro/src/math/math_crc.c
    sdk/cp.c sdk/memory.c sdk/gx.c sdk/bg.c sdk/obj.c sdk/fs.c sdk/g2d_resources.c sdk/display.c sdk/card.c sdk/power.c sdk/mic.c
    sdk/rtc.c sdk/wireless.c sdk/network.c sdk/math.c texture_detail.c
    field_fences.c fence_art.c fence_depth.c field_stairs.c stair_pictures.c)
target_link_libraries(bw2_g3d PUBLIC SDL3::SDL3)
include(game_sources.cmake)
if(WIN32)
    # The names of the functions in a crash's log
    target_link_libraries(bw2_g3d PUBLIC dbghelp)
else()
    target_link_libraries(bw2_g3d PUBLIC m)
endif()
target_include_directories(bw2_g3d PUBLIC include)
# The recovered SDK retains its original compiler extensions (anonymous unions and zero-length arrays).
target_include_directories(bw2_g3d SYSTEM PUBLIC
    ../lib/nitro/include ../lib/twl/include ../lib/nnsys/include ../lib/dwc/include ../lib/nitrowifi/include
    ../lib/spl/include ../lib/dsprot/include ../lib/irc/include)
# White 2 (-DPC_GAME_VERSION=WHITE2) compiles; it has not been run, for want of its files
set(PC_GAME_VERSION BLACK2 CACHE STRING "The game to build: BLACK2 or WHITE2")
set_property(CACHE PC_GAME_VERSION PROPERTY STRINGS BLACK2 WHITE2)
if(NOT PC_GAME_VERSION MATCHES "^(BLACK2|WHITE2)$")
    message(FATAL_ERROR "PC_GAME_VERSION must be BLACK2 or WHITE2, not ${PC_GAME_VERSION}")
endif()
target_compile_definitions(bw2_g3d PUBLIC POKEBW2_PC=1 ${PC_GAME_VERSION}=1)
# Native resource allocation uses the documented fixes without changing the ROM build.
set_source_files_properties(../src/gfl/g3d_system.c ../src/gfl/arc_util.c ../src/ov012/field_actor.c
    ../src/ov284/evolution_demo.c
    ../src/ov165/plist_sys.c
    ../src/ov036/scrcmd_field_actor.c ../src/ov055/wbt_party.c ../src/ov209/musical_mcss.c
    ../src/ov148/encounter_effect_capture.c ../src/system/screentex.c
    ../src/ov168/btlv_mcss.c
    ../src/ov167/btlv_scu.c ../src/ov168/btlv_effvm.c
    ../src/ov209/sta_acting.c
    ../src/ov055/wbt_tool.c
    ../src/ov086/dowsing.c
    ../src/ov082/union_subdisp.c
    ../src/ov104/field_gimmick_gate.c
    ../src/ov036/field_map_chunk_rd.c
    ../src/system/fest_mission_beacon.c
    ../src/ov012/eventdata_system.c
    ../src/ov215/mailview.c
    ../src/ov079/c_gear_sw.c
    ../src/ov168/btlv_effvm.c
    ../src/ov168/btlv_bg.c
    ../src/ov168/btlv_clact.c
    ../src/ov322/pkwd_book.c
    PROPERTIES COMPILE_DEFINITIONS BUGFIX=1)
# These read or write the console's hardware by its address: the header gives them the port's own copies
set_source_files_properties(../src/ov086/dowsing.c ../src/ov036/fld_vreq.c ../src/system/net_err.c ../src/gfl/wm_icon.c
    ../src/ov000/event_gsync.c
    PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/FInitro/host_addresses.h,-include;nitro/host_addresses.h>")
# The files that draw scenery (maps, buildings and doors, gyms' machinery, a battle's own arena) say so to
# texture_detail.c, which draws a model as the game does and marks what it drew.
set_source_files_properties(../src/ov012/field_g3d_map.c ../src/ov036/field_buildmodel.c ../src/ov036/fld_exp_obj.c
    ../src/ov168/btlv_field.c ../src/ov168/btlv_stage.c
    PROPERTIES COMPILE_DEFINITIONS "GFL_G3DSysDispatchDraw=PcTextureDetail_DispatchDraw;GFL_G3DSysDrawObj=PcTextureDetail_DrawObj;GFL_G3DSysDrawObjBBoxCull=PcTextureDetail_DrawObjBBoxCull")
# The recovered C of this one reads its vector again after writing the answer, which a caller may have put in the same
# place (a thrown ball's particles): matrix.c calls it with a copy.
set_property(SOURCE ../lib/nitro/src/fx/fx_mtx43.c APPEND PROPERTY COMPILE_DEFINITIONS MTX_MultVec43=PcMatrix_MultVec43Apart)
# What closes over the field before a battle is as wide as the window (encounter_opening.c).
set_property(SOURCE ../src/ov036/fieldmap.c APPEND PROPERTY COMPILE_DEFINITIONS EncEff_CallRenderFunc=PcEncounter_Draw
    Fld3DCi_Draw=PcEncounter_DrawCutin)
set_property(SOURCE ../src/ov146/event_encounter_cutin.c APPEND PROPERTY COMPILE_DEFINITIONS EventFieldEffect_CreateBattleCutin=PcEncounter_StartCutin)
set_property(SOURCE ../src/ov148/encounter_effect_capture.c APPEND PROPERTY COMPILE_DEFINITIONS GFL_VBlankTCBAdd=PcEncounter_CaptureNext)
set_property(SOURCE ../src/ov149/encounter_effect_model.c APPEND PROPERTY COMPILE_DEFINITIONS GFL_G3DScreenTexCapture=PcEncounter_Capture)
# What an effect asks of a Pokémon's shadow also goes to the shadows of the real map.
set_property(SOURCE ../src/ov168/btlv_effvm.c APPEND PROPERTY COMPILE_DEFINITIONS BtlvMcss_SetShadowVanish=PcBattleWorld_SetShadowVanish)
# Where a Pokémon is comes with how large it is: its shadow on the map shrinks as it goes into a ball.
set_property(SOURCE ../src/ov168/btlv_mcss.c APPEND PROPERTY COMPILE_DEFINITIONS MCSS_GetPositionOffset=PcBattleWorld_GetPositionOffset)
# A ball thrown at a wild Pokémon is shown from close by (ball_throw/): what the game's script does is listened to, and
# its picture is left out while the port's own is shown.
set_property(SOURCE ../src/ov167/btl_client.c APPEND PROPERTY COMPILE_DEFINITIONS BtlvEffect_StartBallThrow=PcThrow_Start)
set_property(SOURCE ../src/ov168/btlv_effect.c APPEND PROPERTY COMPILE_DEFINITIONS BtlvCamera_Main=PcThrow_CameraMain BtlvEffvm_Start=PcDeploy_EffectStart
    BtlvMcss_Draw=PcThrow_DrawSprites Particle_DrawAndUpdateAll=PcThrow_DrawParticles)
set_property(SOURCE ../src/ov168/btlv_effvm.c APPEND PROPERTY COMPILE_DEFINITIONS GFL_SndSEPlay=PcThrow_Sound
    BtlvClact_SetAnimSeq=PcThrow_ActorAnim)
# The registration of a caught Pokémon runs inside the port's own process (registration_ui.c), which draws it and is told
# when the entry was read, the question asked and the screen left.
set_property(SOURCE ../src/ov297/pokedex_registration.c APPEND PROPERTY COMPILE_DEFINITIONS POKEDEX_REGISTRATION_PROC_FUNCTIONS=PcRegistration_Game
    PokedexInfo_SetReady=PcRegistration_SetReady PokedexNickname_Start=PcRegistration_Ask GFL_FadeSet=PcRegistration_Fade)
# These recovered files keep locals, helpers and flat initializers that the original compiler accepted silently.
if(NOT MSVC)
    set_source_files_properties(../src/ov332/key_system_util.c ../src/ov332/key_system_net.c
        ../src/ov324/pkwd_briefing.c ../src/ov307/egg_demo_view.c ../src/ov295/game_clear_save.c
        ../src/ov255/box_search.c ../src/ov255/box2_bmp.c ../src/ov143/monolith_tool.c
        ../src/ov143/monolith_record.c
        ../src/ov326/win_record.c
        PROPERTIES COMPILE_OPTIONS "-Wno-missing-braces;-Wno-unused-variable;-Wno-unused-function")
endif()
if(NOT MSVC)
    set_source_files_properties(../src/ov145/medalbox.c ../src/ov309/fmission_app.c ../src/ov309/fmission_app_draw.c
        PROPERTIES COMPILE_OPTIONS
        "-Wno-unused-variable;-Wno-error=sometimes-uninitialized")
endif()
set_target_properties(bw2_g3d PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(MSVC)
    target_compile_options(bw2_g3d PRIVATE /W3 /WX)
else()
    # Eight of the decompilation's own files trip one warning each under -Werror with this compiler; the exception is
    # theirs alone, so that nothing else is built with the warning off (a build needs no flags of its own)
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov142/itemmenu.c ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov142/itemmenu_disp.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov143/monolith_mission_info.c ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov185/pmsiv_wordwin.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov255/box2.c ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov266/staff_roll_main.c
        ${CMAKE_CURRENT_SOURCE_DIR}/../src/ov299/pokedex_list_obj.c
        PROPERTIES COMPILE_OPTIONS "-Wno-error=sometimes-uninitialized")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../src/ov104/field_gimmick_gate.c
        PROPERTIES COMPILE_OPTIONS "-Wno-error=tautological-constant-out-of-range-compare")
    target_compile_options(bw2_g3d PRIVATE -Wall -Werror -ffunction-sections -fdata-sections)
endif()

function(pc_dead_strip target)
    if(APPLE)
        target_link_options(${target} PRIVATE -Wl,-dead_strip)
    elseif(NOT MSVC)
        target_link_options(${target} PRIVATE -Wl,--gc-sections)
    endif()
endfunction()

add_library(pc_layout STATIC layout.c ui_space.c)
include(sequence.cmake)
target_include_directories(pc_layout PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
add_executable(pokebw2-pc main.c log.c file_map.c video.c gx_video.c gx_pipelines.c gx_frame.c gx_world.c gx_capture.c boot.c boot_scene.c encounter_opening.c boot_test.c dex_ui.c dex_media.c dex_skin.c ui_draw.c ui_theme.c ui_widgets.c ui_frame.c ability_banner.c ui_motion.c ui_components.c ui_input.c ui_layout.c ui_skin.c ui_assets.c party_ui.c party_view.c menu_ui.c menu_apps.c menu_bag.c menu_summary.c menu_mail.c mail_paper.c menu_phrase.c menu_map.c bag_view.c trainer_ui.c cell_art.c medal_view.c save_ui.c link_ui.c settings.c settings_ui.c battle_ui.c battle_camera.c xtransceiver_ui.c overlay_ui.c cgear_ui.c field_windows.c glyph.c dialogue_text.c dialogue_window.c speaker_point.c naming_ui.c box_ui.c side_fill.c scene_speech.c registration_ui.c start_ui.c talk_frame.c battle_menu.c battle_world/grass.c battle_world/stairs.c battle_world/deadwood.c battle_world/plants.c battle_world/sea.c battle_world/extend.c battle_world/capture.c battle_world/placement.c battle_world/validate.c battle_world/layout.c battle_world/overrides.c battle_world/visibility.c battle_world/repair.c battle_world/rebuild.c battle_world/backs.c battle_world/shapes.c battle_world/fences.c battle_world/trees.c battle_world/texels.c battle_world/scene.c battle_world/debug.c battle_world/audit.c battle_world/snapshot.c battle_world/chunk.c battle_world/lighting.c battle_world/clearing.c ball_throw/throw.c ball_throw/timeline.c ball_throw/ball.c ball_throw/light.c ball_throw/sprite.c ball_throw/draw.c ball_throw/sendout.c ball_throw/deploy.c screens/tutor.c screens/mailbox.c screens/hall_of_fame.c screens/manual.c screens/monolith.c screens/pass_power.c screens/mission.c screens/pal_pad.c screens/picture.c screens/boards.c screens/diplomas.c screens/pokestar.c screens/pokestar_film.c screens/pokestar_book.c screens/pokestar_theater.c screens/pokestar_records.c screens/pokestar_cinema.c screens/pokestar_set.c screens/facilities.c screens/medals.c screens/extras.c scenery/scenery.c scenery/edges.c scenery/pictures.c audio.c bgm.c save.c save_guard.c timing.c
    ${SHADER_HEADERS})
target_include_directories(pokebw2-pc PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
foreach(asset naming naming-key start field-shade field-command field-heading field-member field-icon cgear call-header footer tab row light-row button)
    configure_file(assets/menu/${asset}.svg assets/menu/${asset}.svg COPYONLY)
endforeach()
foreach(asset placements repairs)
    configure_file(assets/battle_world/${asset}.tsv assets/battle_world/${asset}.tsv COPYONLY)
endforeach()
foreach(asset command enemy-hp player-hp move action icons notice keys)
    configure_file(assets/battle/${asset}.svg assets/battle/${asset}.svg COPYONLY)
endforeach()
target_link_libraries(pokebw2-pc PRIVATE pc_layout bw2_g3d pc_sequence SDL3::SDL3 Freetype::Freetype PkgConfig::RSVG)
pc_dead_strip(pokebw2-pc)

function(pc_warnings target)
    set_target_properties(${target} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()
pc_warnings(pc_layout)
pc_warnings(pokebw2-pc)

include(CTest)
option(PC_GPU_TESTS "Run tests that require a display and Vulkan device" OFF)
set(PC_GAME_DATA "" CACHE PATH "Extracted Black 2 files for original-resource rendering tests")
if(BUILD_TESTING)
    add_executable(pc-sort-test tests/sort_test.c)
    target_link_libraries(pc-sort-test PRIVATE bw2_g3d)
    pc_warnings(pc-sort-test)
    add_test(NAME pc-sdk-sort COMMAND pc-sort-test)
    set_tests_properties(pc-sdk-sort PROPERTIES LABELS "cpu")
    add_executable(pc-timing-test tests/timing_test.c timing.c)
    target_include_directories(pc-timing-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    pc_warnings(pc-timing-test)
    add_test(NAME pc-fixed-timing COMMAND pc-timing-test)
    add_executable(pc-layout-test tests/layout_test.c)
    target_link_libraries(pc-layout-test PRIVATE pc_layout)
    pc_warnings(pc-layout-test)
    add_test(NAME pc-layout COMMAND pc-layout-test)
    add_executable(pc-ui-space-test tests/ui_space_test.c)
    target_link_libraries(pc-ui-space-test PRIVATE pc_layout)
    pc_warnings(pc-ui-space-test)
    add_test(NAME pc-ui-space COMMAND pc-ui-space-test)
    set_tests_properties(pc-ui-space PROPERTIES LABELS "cpu")
    add_executable(pc-glyph-test tests/glyph_test.c glyph.c dialogue_text.c)
    target_link_libraries(pc-glyph-test PRIVATE bw2_g3d pc_layout)
    pc_dead_strip(pc-glyph-test)
    pc_warnings(pc-glyph-test)
    add_test(NAME pc-glyph COMMAND pc-glyph-test)
    set_tests_properties(pc-glyph PROPERTIES LABELS "cpu")
    add_executable(pc-dialogue-window-test tests/dialogue_window_test.c dialogue_window.c dialogue_text.c glyph.c speaker_point.c ui_layout.c)
    target_link_libraries(pc-dialogue-window-test PRIVATE bw2_g3d pc_layout)
    pc_dead_strip(pc-dialogue-window-test)
    pc_warnings(pc-dialogue-window-test)
    add_test(NAME pc-dialogue-window COMMAND pc-dialogue-window-test)
    set_tests_properties(pc-dialogue-window PROPERTIES LABELS "cpu")
    add_executable(pc-speaker-point-test tests/speaker_point_test.c speaker_point.c)
    pc_warnings(pc-speaker-point-test)
    add_test(NAME pc-speaker-point COMMAND pc-speaker-point-test)
    set_tests_properties(pc-speaker-point PROPERTIES LABELS "cpu")
    add_executable(pc-matrix-test tests/matrix_test.c)
    target_link_libraries(pc-matrix-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-matrix-test)
    pc_warnings(pc-matrix-test)
    add_test(NAME pc-matrix COMMAND pc-matrix-test)
    set_tests_properties(pc-matrix PROPERTIES LABELS "cpu")
    add_executable(pc-abi-test tests/abi_test.c)
    target_link_libraries(pc-abi-test PRIVATE bw2_g3d)
    pc_warnings(pc-abi-test)
    add_test(NAME pc-64bit-abi COMMAND pc-abi-test)
    add_executable(pc-renderer-test tests/renderer_test.c)
    target_link_libraries(pc-renderer-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-renderer-test)
    pc_warnings(pc-renderer-test)
    add_test(NAME pc-original-renderer COMMAND pc-renderer-test)
    add_executable(pc-ui-controls-test tests/ui_controls_test.c ui_layout.c)
    target_include_directories(pc-ui-controls-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pc-ui-controls-test PRIVATE bw2_g3d)
    pc_warnings(pc-ui-controls-test)
    add_test(NAME pc-ui-controls COMMAND pc-ui-controls-test)
    add_executable(pc-settings-test tests/settings_test.c settings.c)
    target_link_libraries(pc-settings-test PRIVATE bw2_g3d pc_layout)
    pc_warnings(pc-settings-test)
    add_test(NAME pc-settings COMMAND pc-settings-test)
    set_tests_properties(pc-settings PROPERTIES LABELS "cpu")
    add_executable(pc-battle-camera-test tests/battle_camera_test.c battle_camera.c)
    pc_warnings(pc-battle-camera-test)
    add_test(NAME pc-battle-camera COMMAND pc-battle-camera-test)
    add_executable(pc-bgm-test tests/bgm_test.c bgm.c)
    target_include_directories(pc-bgm-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    pc_warnings(pc-bgm-test)
    add_test(NAME pc-bgm COMMAND pc-bgm-test)
    set_tests_properties(pc-bgm PROPERTIES LABELS "cpu")
    add_executable(pc-controller-test tests/controller_test.c settings.c)
    target_link_libraries(pc-controller-test PRIVATE bw2_g3d pc_layout)
    pc_dead_strip(pc-controller-test)
    pc_warnings(pc-controller-test)
    add_test(NAME pc-controller COMMAND pc-controller-test)
    set_tests_properties(pc-controller PROPERTIES LABELS "cpu")
    add_executable(pc-ui-input-test tests/ui_input_test.c ui_input.c settings.c)
    target_link_libraries(pc-ui-input-test PRIVATE bw2_g3d pc_layout)
    pc_dead_strip(pc-settings-test)
    pc_dead_strip(pc-ui-input-test)
    pc_warnings(pc-ui-input-test)
    add_test(NAME pc-ui-input COMMAND pc-ui-input-test)
    add_executable(pc-ui-motion-test tests/ui_motion_test.c ui_motion.c ui_space.c)
    target_link_libraries(pc-ui-motion-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-ui-motion-test)
    pc_warnings(pc-ui-motion-test)
    add_test(NAME pc-ui-motion COMMAND pc-ui-motion-test)
    add_executable(pc-host-cleanup-test tests/host_cleanup_test.c)
    target_link_libraries(pc-host-cleanup-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-host-cleanup-test)
    pc_warnings(pc-host-cleanup-test)
    add_test(NAME pc-host-cleanup COMMAND pc-host-cleanup-test "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
    set_tests_properties(pc-host-cleanup PROPERTIES LABELS "cpu")
    set_tests_properties(pc-ui-input PROPERTIES LABELS "cpu")
    add_executable(pc-ui-text-test tests/ui_text_test.c ui_draw.c glyph.c ui_theme.c ui_widgets.c)
    target_link_libraries(pc-ui-text-test PRIVATE bw2_g3d Freetype::Freetype pc_layout)
    pc_dead_strip(pc-ui-text-test)
    pc_warnings(pc-ui-text-test)
    add_test(NAME pc-ui-text COMMAND pc-ui-text-test "${CMAKE_CURRENT_SOURCE_DIR}/")
    set_tests_properties(pc-ui-controls pc-ui-text PROPERTIES LABELS "cpu")
    add_executable(pc-native-transform-test tests/native_transform_test.c)
    target_link_libraries(pc-native-transform-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-native-transform-test)
    pc_warnings(pc-native-transform-test)
    add_test(NAME pc-native-transform COMMAND pc-native-transform-test)
    set_tests_properties(pc-native-transform PROPERTIES LABELS "cpu")
    add_executable(pc-backup-test tests/backup_test.c save_guard.c)
    target_link_libraries(pc-backup-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-backup-test)
    pc_warnings(pc-backup-test)
    add_test(NAME pc-backup COMMAND pc-backup-test)
    add_executable(pc-battle-world-test tests/battle_world_test.c battle_world/grass.c battle_world/stairs.c battle_world/deadwood.c battle_world/plants.c battle_world/sea.c battle_world/placement.c battle_world/visibility.c
        battle_world/chunk.c battle_world/snapshot.c battle_world/validate.c battle_world/layout.c battle_world/repair.c battle_world/rebuild.c battle_world/backs.c battle_world/shapes.c battle_world/fences.c battle_world/trees.c battle_world/texels.c)
    target_link_libraries(pc-battle-world-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-battle-world-test)
    pc_warnings(pc-battle-world-test)
    add_test(NAME pc-battle-world COMMAND pc-battle-world-test)
    set_tests_properties(pc-battle-world PROPERTIES LABELS "cpu")
    add_executable(pc-throw-timeline-test tests/throw_timeline_test.c ball_throw/timeline.c)
    target_link_libraries(pc-throw-timeline-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-throw-timeline-test)
    pc_warnings(pc-throw-timeline-test)
    add_test(NAME pc-throw-timeline COMMAND pc-throw-timeline-test)
    set_tests_properties(pc-throw-timeline PROPERTIES LABELS "cpu")
    add_executable(pc-throw-ball-test tests/throw_ball_test.c ball_throw/ball.c)
    target_link_libraries(pc-throw-ball-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-throw-ball-test)
    pc_warnings(pc-throw-ball-test)
    add_test(NAME pc-throw-ball COMMAND pc-throw-ball-test)
    set_tests_properties(pc-throw-ball PROPERTIES LABELS "cpu")
    add_executable(pc-throw-light-test tests/throw_light_test.c ball_throw/light.c)
    target_link_libraries(pc-throw-light-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-throw-light-test)
    pc_warnings(pc-throw-light-test)
    add_test(NAME pc-throw-light COMMAND pc-throw-light-test)
    set_tests_properties(pc-throw-light PROPERTIES LABELS "cpu")
    add_executable(pc-throw-sprite-test tests/throw_sprite_test.c ball_throw/sprite.c)
    target_link_libraries(pc-throw-sprite-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-throw-sprite-test)
    pc_warnings(pc-throw-sprite-test)
    add_test(NAME pc-throw-sprite COMMAND pc-throw-sprite-test)
    set_tests_properties(pc-throw-sprite PROPERTIES LABELS "cpu")
    add_executable(pc-throw-sendout-test tests/throw_sendout_test.c ball_throw/sendout.c)
    target_link_libraries(pc-throw-sendout-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-throw-sendout-test)
    pc_warnings(pc-throw-sendout-test)
    add_test(NAME pc-throw-sendout COMMAND pc-throw-sendout-test)
    set_tests_properties(pc-throw-sendout PROPERTIES LABELS "cpu")
    add_executable(pc-battle-clearing-test tests/clearing_test.c battle_world/clearing.c battle_world/placement.c battle_world/layout.c)
    target_link_libraries(pc-battle-clearing-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-battle-clearing-test)
    pc_warnings(pc-battle-clearing-test)
    add_test(NAME pc-battle-clearing COMMAND pc-battle-clearing-test)
    set_tests_properties(pc-battle-clearing PROPERTIES LABELS "cpu")
    add_executable(pc-battle-bag-test tests/battle_bag_test.c ../src/ov286/b_bag_item.c)
    target_link_libraries(pc-battle-bag-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-battle-bag-test)
    pc_warnings(pc-battle-bag-test)
    add_test(NAME pc-battle-bag COMMAND pc-battle-bag-test)
    set_tests_properties(pc-battle-bag PROPERTIES LABELS "cpu")
    add_executable(pc-texture-detail-test tests/texture_detail_test.c)
    target_link_libraries(pc-texture-detail-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-texture-detail-test)
    pc_warnings(pc-texture-detail-test)
    add_test(NAME pc-texture-detail COMMAND pc-texture-detail-test)
    set_tests_properties(pc-texture-detail PROPERTIES LABELS "cpu")
    add_executable(pc-field-fences-test tests/field_fences_test.c)
    target_link_libraries(pc-field-fences-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-field-fences-test)
    pc_warnings(pc-field-fences-test)
    add_test(NAME pc-field-fences COMMAND pc-field-fences-test)
    set_tests_properties(pc-field-fences PROPERTIES LABELS "cpu")
    add_executable(pc-field-stairs-test tests/field_stairs_test.c)
    target_link_libraries(pc-field-stairs-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-field-stairs-test)
    pc_warnings(pc-field-stairs-test)
    add_test(NAME pc-field-stairs COMMAND pc-field-stairs-test)
    set_tests_properties(pc-field-stairs PROPERTIES LABELS "cpu")
    add_executable(pc-battle-extend-test tests/battle_extend_test.c battle_world/extend.c battle_world/snapshot.c battle_world/chunk.c)
    target_link_libraries(pc-battle-extend-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-battle-extend-test)
    pc_warnings(pc-battle-extend-test)
    add_test(NAME pc-battle-extend COMMAND pc-battle-extend-test)
    set_tests_properties(pc-battle-extend PROPERTIES LABELS "cpu")
    add_executable(pc-battle-backs-test tests/backs_test.c battle_world/backs.c battle_world/snapshot.c battle_world/texels.c)
    target_link_libraries(pc-battle-backs-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-battle-backs-test)
    pc_warnings(pc-battle-backs-test)
    add_test(NAME pc-battle-backs COMMAND pc-battle-backs-test)
    set_tests_properties(pc-battle-backs PROPERTIES LABELS "cpu")
    add_executable(pc-fence-depth-test tests/fence_depth_test.c)
    target_link_libraries(pc-fence-depth-test PRIVATE bw2_g3d)
    pc_dead_strip(pc-fence-depth-test)
    pc_warnings(pc-fence-depth-test)
    add_test(NAME pc-fence-depth COMMAND pc-fence-depth-test)
    set_tests_properties(pc-fence-depth PROPERTIES LABELS "cpu")
    add_test(NAME pc-texture-ownership COMMAND ${CMAKE_COMMAND} -DPC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/texture_ownership.cmake)
    set_tests_properties(pc-texture-ownership PROPERTIES LABELS "cpu")
    add_test(NAME pc-theme-colours COMMAND ${CMAKE_COMMAND} -DPC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/theme_colours.cmake)
    set_tests_properties(pc-theme-colours PROPERTIES LABELS "cpu")
    add_test(NAME pc-help COMMAND pokebw2-pc --help)
    add_test(NAME pc-invalid-frames COMMAND pokebw2-pc --frames -1)
    set_tests_properties(pc-invalid-frames PROPERTIES WILL_FAIL TRUE)
    set_tests_properties(pc-fixed-timing pc-layout pc-64bit-abi pc-original-renderer pc-backup pc-help pc-invalid-frames
        PROPERTIES LABELS "cpu")
    if(PC_GPU_TESTS)
        add_test(NAME pc-vulkan COMMAND pokebw2-pc --frames 12 --resize-test)
        set_tests_properties(pc-vulkan PROPERTIES TIMEOUT 30)
        add_test(NAME pc-model-renderer COMMAND pokebw2-pc
            --model ${CMAKE_CURRENT_SOURCE_DIR}/../res/graphics/psel/34.nsbmd --frames 12)
        add_test(NAME pc-animated-model-renderer COMMAND pokebw2-pc
            --model ${CMAKE_CURRENT_SOURCE_DIR}/../res/graphics/psel/34.nsbmd
            --animation ${CMAKE_CURRENT_SOURCE_DIR}/../res/graphics/psel/35.nsbca --frames 12)
        set_tests_properties(pc-model-renderer pc-animated-model-renderer PROPERTIES TIMEOUT 30)
        set_tests_properties(pc-vulkan pc-model-renderer pc-animated-model-renderer
            PROPERTIES LABELS "graphics" RESOURCE_LOCK pc_display)
        if(PC_GAME_DATA)
            if(NOT EXISTS "${PC_GAME_DATA}/a/1/6/8")
                message(FATAL_ERROR "PC_GAME_DATA must point to the extracted files directory")
            endif()
            add_test(NAME pc-intro-renderer COMMAND pokebw2-pc --data-root ${PC_GAME_DATA}
                --frames 60 --resize-test)
            set_tests_properties(pc-intro-renderer PROPERTIES TIMEOUT 60)
            add_test(NAME pc-title-sprites COMMAND pokebw2-pc --title-sprite --data-root ${PC_GAME_DATA}
                --frames 60)
            add_test(NAME pc-title-process COMMAND pokebw2-pc --title --data-root ${PC_GAME_DATA}
                --frames 120)
            set_tests_properties(pc-title-sprites pc-title-process PROPERTIES TIMEOUT 90)
            add_test(NAME pc-main-menu COMMAND pokebw2-pc --menu --data-root ${PC_GAME_DATA} --frames 120)
            set_tests_properties(pc-main-menu PROPERTIES TIMEOUT 90
                ENVIRONMENT "POKEBW2_SAVE_FILE=${CMAKE_CURRENT_BINARY_DIR}/menu-test.sav;SDL_AUDIODRIVER=dummy")
            add_test(NAME pc-new-game-intro COMMAND pokebw2-pc --new-game --data-root ${PC_GAME_DATA} --frames 300)
            set_tests_properties(pc-new-game-intro PROPERTIES TIMEOUT 90
                ENVIRONMENT "POKEBW2_SAVE_FILE=${CMAKE_CURRENT_BINARY_DIR}/intro-test.sav;SDL_AUDIODRIVER=dummy"
                PASS_REGULAR_EXPRESSION "Rendered sequence audio; peak")
            add_test(NAME pc-entry-movies COMMAND pokebw2-pc --boot --data-root ${PC_GAME_DATA} --frames 4000)
            set_tests_properties(pc-entry-movies PROPERTIES TIMEOUT 180
                ENVIRONMENT "POKEBW2_SAVE_FILE=${CMAKE_CURRENT_BINARY_DIR}/movies-test.sav;SDL_AUDIODRIVER=dummy"
                PASS_REGULAR_EXPRESSION "Starting original application TITLE_PROC_FUNCTIONS")
            set_tests_properties(pc-intro-renderer pc-title-sprites pc-title-process pc-main-menu
                pc-new-game-intro pc-entry-movies PROPERTIES LABELS "graphics" RESOURCE_LOCK pc_display)
        endif()
    endif()
endif()
