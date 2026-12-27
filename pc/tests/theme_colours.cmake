# The port's screens take their colours from pc/ui_theme.h, and its pictures from the tokens dex_skin.c puts in
# (pc/UI_DESIGN.md, section 5): no screen holds a colour of its own.
set(screens battle_ui battle_menu box_ui dex_ui menu_ui menu_apps menu_bag menu_mail menu_map menu_phrase menu_summary link_ui
    overlay_ui party_ui party_view save_ui side_fill start_ui ui_components ui_widgets ui_frame trainer_ui settings_ui
    naming_ui xtransceiver_ui bag_view talk_frame ability_banner)
foreach(screen ${screens})
    file(READ "${PC_DIR}/${screen}.c" text)
    string(REGEX MATCH "0x[0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][^0-9a-fA-F]" found "${text}")
    if(found)
        message(FATAL_ERROR "${screen}.c holds a colour of its own (${found}): use a token of ui_theme.h")
    endif()
endforeach()
# The shared controls' pictures and the keyboard's name the theme's colours and no others
foreach(picture menu/button menu/tab menu/naming menu/naming-key menu/footer)
    file(READ "${PC_DIR}/assets/${picture}.svg" text)
    string(REGEX MATCH "(fill|stroke|stop-color)=\"#[0-9a-fA-F]+" found "${text}")
    if(found)
        message(FATAL_ERROR "assets/${picture}.svg holds a colour of its own (${found}): name a token in braces")
    endif()
endforeach()
# A colour that differs between the versions and is no token is a pair, which dex_skin.c reads by its places
file(GLOB pictures "${PC_DIR}/assets/*/*.svg")
foreach(picture ${pictures})
    file(READ "${picture}" text)
    set(colour "#[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]")
    string(REGEX REPLACE "{${colour}[|]${colour}}" "" text "${text}")
    if(text MATCHES "{#")
        message(FATAL_ERROR "${picture} holds a pair of colours that is not {#rrggbb|#rrggbb}")
    endif()
endforeach()
