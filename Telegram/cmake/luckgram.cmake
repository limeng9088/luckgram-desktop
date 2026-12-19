# Luckgram Desktop additions (D1). Kept in one file so upstream merges only
# touch the single include() line in Telegram/CMakeLists.txt.

set(LUCKGRAM_BUILD_NUMBER "0" CACHE STRING "CI run number shown on the about page.")
set(LUCKGRAM_COMMIT "" CACHE STRING "Git commit shown on the about page.")
option(LUCKGRAM_CI_BUILD "CI screenshot build only: screenshot mode and Telegram test-server login. Never for releases." OFF)
option(LUCKGRAM_DEV "Dev build: api-dev.luckgram.cc, debug switches and page (D2)." OFF)
option(LUCKGRAM_TESTS "Build luckgram_tests (Luckgram pure logic unit tests)." OFF)
option(LUCKGRAM_REQUIRE_API_CREDENTIALS "Fail unless real api_id / api_hash are given (CI)." OFF)

if (LUCKGRAM_REQUIRE_API_CREDENTIALS)
    if (TDESKTOP_API_TEST)
        message(FATAL_ERROR "Luckgram: TDESKTOP_API_TEST is not allowed, provide TG_API_ID / TG_API_HASH.")
    endif()
    if (NOT TDESKTOP_API_ID MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Luckgram: TDESKTOP_API_ID (secret TG_API_ID) is missing or not a number.")
    endif()
    if (NOT TDESKTOP_API_HASH MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "Luckgram: TDESKTOP_API_HASH (secret TG_API_HASH) is missing or not hex.")
    endif()
endif()

nice_target_sources(Telegram ${src_loc}
PRIVATE
    luckgram/luckgram_brand.cpp
    luckgram/luckgram_brand.h
    luckgram/luckgram_desktop.cpp
    luckgram/luckgram_desktop.h
    luckgram/luckgram_intro.cpp
    luckgram/luckgram_intro.h
    luckgram/discover/luckgram_discover_logic.cpp
    luckgram/discover/luckgram_discover_logic.h
    luckgram/discover/luckgram_discover_offline.cpp
    luckgram/discover/luckgram_discover_offline.h
    luckgram/discover/luckgram_discover_storage.cpp
    luckgram/discover/luckgram_discover_storage.h
    luckgram/discover/luckgram_nearby_logic.cpp
    luckgram/discover/luckgram_nearby_logic.h
    luckgram/discover/luckgram_nearby_state.cpp
    luckgram/discover/luckgram_nearby_state.h
    luckgram/discover/luckgram_scan_logic.cpp
    luckgram/discover/luckgram_scan_logic.h
    luckgram/discover/luckgram_scan_ui.cpp
    luckgram/discover/luckgram_scan_ui.h
    luckgram/discover/luckgram_square_logic.cpp
    luckgram/discover/luckgram_square_logic.h
    luckgram/discover/luckgram_square_compose.cpp
    luckgram/discover/luckgram_square_compose.h
    luckgram/discover/luckgram_silent_link.cpp
    luckgram/discover/luckgram_silent_link.h
    luckgram/discover/luckgram_square_ui.cpp
    luckgram/discover/luckgram_square_ui.h
    luckgram/media/luckgram_image_prepare.cpp
    luckgram/media/luckgram_image_prepare.h
    luckgram/media/luckgram_round_video.cpp
    luckgram/media/luckgram_round_video.h
    luckgram/media/luckgram_round_video_logic.cpp
    luckgram/media/luckgram_round_video_logic.h
    luckgram/update/luckgram_update.cpp
    luckgram/update/luckgram_update.h
    luckgram/update/luckgram_update_logic.cpp
    luckgram/update/luckgram_update_logic.h
    luckgram/platform/luckgram_update_platform.h
    luckgram/calls/luckgram_call_recording.cpp
    luckgram/calls/luckgram_call_recording.h
    luckgram/calls/luckgram_call_recording_encoder.cpp
    luckgram/calls/luckgram_call_recording_encoder.h
    luckgram/calls/luckgram_call_recording_logic.cpp
    luckgram/calls/luckgram_call_recording_logic.h
    settings/sections/settings_luckgram_call_recording.cpp
    settings/sections/settings_luckgram_call_recording.h
    luckgram/media/luckgram_video_transcode.cpp
    luckgram/media/luckgram_video_transcode.h
    settings/sections/settings_luckgram_discover.cpp
    settings/sections/settings_luckgram_discover.h
    luckgram/luckgram_onboarding.cpp
    luckgram/luckgram_onboarding.h
    luckgram/luckgram_onboarding_logic.cpp
    luckgram/luckgram_onboarding_logic.h
    luckgram/luckgram_screenshots.cpp
    luckgram/luckgram_screenshots.h
    luckgram/luckgram_ci_login.cpp
    luckgram/luckgram_ci_login.h
    # D2 foundation
    luckgram/luckgram_ai.cpp
    luckgram/luckgram_ai.h
    luckgram/luckgram_api.cpp
    luckgram/luckgram_api.h
    luckgram/luckgram_compose_panel.cpp
    luckgram/luckgram_compose_panel.h
    luckgram/cicy/luckgram_cicy.cpp
    luckgram/cicy/luckgram_cicy.h
    luckgram/luckgram_compose_slots.cpp
    luckgram/luckgram_compose_slots.h
    luckgram/luckgram_features.cpp
    luckgram/luckgram_features.h
    luckgram/luckgram_save_to_saved.cpp
    luckgram/luckgram_save_to_saved.h
    luckgram/luckgram_secure_store.cpp
    luckgram/luckgram_secure_store.h
    luckgram/luckgram_logout_logic.cpp
    luckgram/luckgram_logout_logic.h
    luckgram/luckgram_service.cpp
    luckgram/luckgram_service.h
    luckgram/luckgram_settings.cpp
    luckgram/luckgram_settings.h
    luckgram/luckgram_storage.cpp
    luckgram/luckgram_storage.h
    luckgram/luckgram_storage_logic.cpp
    luckgram/luckgram_storage_logic.h
    luckgram/luckgram_strings.cpp
    luckgram/luckgram_strings.h
    luckgram/translate/translate_logic.cpp
    luckgram/translate/translate_logic.h
    luckgram/quickreplies/quick_replies.cpp
    luckgram/quickreplies/quick_replies.h
    luckgram/quickreplies/quick_replies_logic.cpp
    luckgram/quickreplies/quick_replies_logic.h
    luckgram/selectall/select_all.cpp
    luckgram/selectall/select_all.h
    luckgram/selectall/select_all_logic.cpp
    luckgram/selectall/select_all_logic.h
    luckgram/transcribe/luckgram_dictation.cpp
    luckgram/transcribe/luckgram_dictation.h
    luckgram/transcribe/luckgram_transcribe.cpp
    luckgram/transcribe/luckgram_transcribe.h
    luckgram/transcribe/luckgram_transcribe_logic.cpp
    luckgram/transcribe/luckgram_transcribe_logic.h
    luckgram/translate/translate_out.cpp
    luckgram/translate/translate_out.h
    luckgram/translate/translate_service.cpp
    luckgram/translate/translate_service.h
    settings/sections/settings_luckgram.cpp
    settings/sections/settings_luckgram.h
    # D12 Pro, account link
    luckgram/pro/luckgram_pro.cpp
    luckgram/pro/luckgram_pro.h
    luckgram/pro/luckgram_pro_logic.cpp
    luckgram/pro/luckgram_pro_logic.h
    settings/sections/settings_luckgram_pro.cpp
    settings/sections/settings_luckgram_pro.h
    settings/sections/settings_luckgram_agents.cpp
    settings/sections/settings_luckgram_agents.h
    # D12 built-in Xray
    luckgram/xray/luckgram_xray.cpp
    luckgram/xray/luckgram_xray.h
    luckgram/xray/luckgram_xray_logic.cpp
    luckgram/xray/luckgram_xray_logic.h
    settings/sections/settings_luckgram_quick_replies.cpp
    settings/sections/settings_luckgram_quick_replies.h
    settings/sections/settings_luckgram_translate.cpp
    settings/sections/settings_luckgram_translate.h
    # D7 AI
    luckgram/ai/ai_agents.cpp
    luckgram/ai/ai_agents.h
    luckgram/ai/ai_market.cpp
    luckgram/ai/ai_market.h
    luckgram/ai/ai_assistant.cpp
    luckgram/ai/ai_assistant_row.cpp
    luckgram/ai/ai_assistant_row.h
    luckgram/ai/ai_assistant.h
    luckgram/ai/ai_image.cpp
    luckgram/ai/ai_image.h
    luckgram/ai/ai_registry.cpp
    luckgram/ai/ai_registry.h
    luckgram/ai/ai_store.cpp
    luckgram/ai/ai_store.h
    # D7 AI: chat summary (19)
    luckgram/ai/ai_summary.cpp
    luckgram/ai/ai_summary.h
    # D7 AI: ✦ writing menu
    luckgram/ai/ai_advisor.cpp
    luckgram/ai/ai_advisor.h
    luckgram/ai/ai_advisor_skill.h
    luckgram/ai/ai_advisor_skill_data.cpp
    luckgram/ai/ai_reply.cpp
    luckgram/ai/ai_reply.h
    luckgram/ai/ai_post.cpp
    luckgram/ai/ai_post.h
    luckgram/ai/ai_writing.cpp
    luckgram/ai/ai_writing.h
    luckgram/ai/ai_writing_registry.cpp
    luckgram/ai/ai_writing_registry.h
    # D7 AI: pure logic (also in luckgram_tests)
    luckgram/ai/ai_advisor_logic.cpp
    luckgram/ai/ai_advisor_logic.h
    luckgram/ai/ai_agents_logic.cpp
    luckgram/ai/ai_agents_logic.h
    luckgram/ai/ai_compose_logic.cpp
    luckgram/ai/ai_compose_logic.h
    luckgram/ai/ai_image_logic.cpp
    luckgram/ai/ai_image_logic.h
    luckgram/ai/ai_conversation_logic.cpp
    luckgram/ai/ai_conversation_logic.h
    luckgram/ai/ai_market_logic.cpp
    luckgram/ai/ai_market_logic.h
    luckgram/ai/ai_markdown_logic.cpp
    luckgram/ai/ai_markdown_logic.h
    luckgram/ai/ai_summary_logic.cpp
    luckgram/ai/ai_summary_logic.h
    # D12 account backup file
    luckgram/backup/luckgram_backup.cpp
    luckgram/backup/luckgram_backup.h
    luckgram/backup/luckgram_backup_format.cpp
    luckgram/backup/luckgram_backup_format.h
    settings/sections/settings_luckgram_backup.cpp
    settings/sections/settings_luckgram_backup.h
    luckgram/ai/ai_text_logic.cpp
    luckgram/ai/ai_text_logic.h
    # Local MCP server: list accounts, switch the active one
    luckgram/mcp/luckgram_mcp.cpp
    luckgram/mcp/luckgram_mcp.h
    luckgram/mcp/luckgram_mcp_botfather.cpp
    luckgram/mcp/luckgram_mcp_botfather.h
    luckgram/mcp/luckgram_mcp_cloud.cpp
    luckgram/mcp/luckgram_mcp_cloud.h
    luckgram/mcp/luckgram_mcp_cloud_client.cpp
    luckgram/mcp/luckgram_mcp_cloud_client.h
    luckgram/mcp/luckgram_mcp_logic.cpp
    luckgram/mcp/luckgram_mcp_logic.h
    luckgram/mcp/luckgram_mcp_server.cpp
    luckgram/mcp/luckgram_mcp_server.h
    settings/sections/settings_luckgram_mcp.cpp
    settings/sections/settings_luckgram_mcp.h
)

# A generated header rather than a compile definition: switching the option
# rebuilds only luckgram_ci_login.cpp / luckgram_screenshots.cpp and keeps the precompiled header valid.
if (LUCKGRAM_CI_BUILD)
    set(LUCKGRAM_CI_BUILD_VALUE 1)
else()
    set(LUCKGRAM_CI_BUILD_VALUE 0)
endif()
file(CONFIGURE
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/luckgram_gen/luckgram_ci_config.h
    CONTENT "#pragma once\n#define LUCKGRAM_CI_BUILD @LUCKGRAM_CI_BUILD_VALUE@\n"
    @ONLY)
target_include_directories(Telegram PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/luckgram_gen)

# Build number, commit and the dev switch: generated headers too, never
# compile definitions of Telegram. A definition that changes every CI run
# (run number, commit) changes the command line of every Telegram source
# and the precompiled header, so the self-hosted build recompiled almost
# everything each run. file(CONFIGURE) writes only when the content
# changed: a new run number rebuilds luckgram_desktop.cpp, a dev switch
# change luckgram_features.cpp.
if (LUCKGRAM_DEV)
    set(LUCKGRAM_DEV_BUILD_VALUE 1)
else()
    set(LUCKGRAM_DEV_BUILD_VALUE 0)
endif()
file(CONFIGURE
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/luckgram_gen/luckgram_dev_config.h
    CONTENT "#pragma once\n#define LUCKGRAM_DEV_BUILD_VALUE @LUCKGRAM_DEV_BUILD_VALUE@\n"
    @ONLY)
file(CONFIGURE
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/luckgram_gen/luckgram_build_info.h
    CONTENT "#pragma once\n#define LUCKGRAM_BUILD_NUMBER @LUCKGRAM_BUILD_NUMBER@\n#define LUCKGRAM_COMMIT \"@LUCKGRAM_COMMIT@\"\n"
    @ONLY)

# D8 account & privacy: double space (11), hidden chats (12), store-restricted
# channels (13). Own block so other feature branches don't touch these lines.
nice_target_sources(Telegram ${src_loc}
PRIVATE
    luckgram/luckgram_double_bottom.cpp
    luckgram/luckgram_double_bottom.h
    luckgram/luckgram_hidden_chats.cpp
    luckgram/luckgram_hidden_chats.h
    luckgram/luckgram_privacy_logic.cpp
    luckgram/luckgram_privacy_logic.h
    luckgram/luckgram_privacy_ui.cpp
    luckgram/luckgram_privacy_ui.h
    luckgram/luckgram_store_restrictions.cpp
    luckgram/luckgram_store_restrictions.h
    settings/sections/settings_luckgram_privacy.cpp
    settings/sections/settings_luckgram_privacy.h
)

if (LUCKGRAM_TESTS)
    include(${CMAKE_CURRENT_LIST_DIR}/luckgram_tests.cmake)
endif()

# D3 proxy: paste link, QR from a picture, subscriptions, exit country / IP
# (mobile specs#116-#118).
nice_target_sources(Telegram ${src_loc}
PRIVATE
    luckgram/proxy/luckgram_proxy_exit.cpp
    luckgram/proxy/luckgram_proxy_exit.h
    luckgram/proxy/luckgram_proxy_exit_logic.cpp
    luckgram/proxy/luckgram_proxy_exit_logic.h
    luckgram/proxy/luckgram_proxy_import.cpp
    luckgram/proxy/luckgram_proxy_import.h
    luckgram/proxy/luckgram_proxy_import_logic.cpp
    luckgram/proxy/luckgram_proxy_import_logic.h
    luckgram/qr/luckgram_qr_decode.cpp
    luckgram/qr/luckgram_qr_decode.h
)

# QR decoding (D3 pictures, D10 camera): vendored quirc 1.2, ISC license,
# https://github.com/dlbeer/quirc tag v1.2, lib/ files unchanged. C code in
# its own library so it stays out of the C++ precompiled header.
add_library(lib_luckgram_quirc STATIC)
init_target(lib_luckgram_quirc "(external)")
nice_target_sources(lib_luckgram_quirc ${src_loc}
PRIVATE
    luckgram/qr/quirc/decode.c
    luckgram/qr/quirc/identify.c
    luckgram/qr/quirc/quirc.c
    luckgram/qr/quirc/quirc.h
    luckgram/qr/quirc/quirc_internal.h
    luckgram/qr/quirc/version_db.c
)
target_include_directories(lib_luckgram_quirc PUBLIC ${src_loc}/luckgram/qr/quirc)
if (MSVC)
    target_compile_options(lib_luckgram_quirc PRIVATE /W0 /WX-)
else()
    target_compile_options(lib_luckgram_quirc PRIVATE -w)
endif()
if (LINUX)
    target_link_libraries(lib_luckgram_quirc PUBLIC m)
endif()
# Platform parts (M1 §10: luckgram/platform/{win,mac}/).
if (WIN32)
    nice_target_sources(Telegram ${src_loc}
    PRIVATE
        luckgram/platform/win/luckgram_update_win.cpp
    )
elseif (APPLE)
    nice_target_sources(Telegram ${src_loc}
    PRIVATE
        luckgram/platform/mac/luckgram_update_mac.cpp
    )
else()
    nice_target_sources(Telegram ${src_loc}
    PRIVATE
        luckgram/platform/other/luckgram_update_other.cpp
    )
endif()

target_link_libraries(Telegram PRIVATE lib_luckgram_quirc)

# Call recording (D11): the audio device module wrapper is the only Luckgram
# code built against tg_owt headers, so it gets its own library and the
# WebRTC defines stay out of the Telegram target.
#
# Headers and defines only, never the WebRTC libraries: linking
# external_webrtc here put tg_owt a second time at the end of the Telegram
# link line (upstream only links it through lib_tgcalls), which broke the
# link order on Windows (LNK2005 libyuv symbols tg_owt.lib vs avif.lib).
# Telegram gets the WebRTC libraries through lib_tgcalls as upstream does.
add_library(lib_luckgram_call_tap STATIC)
init_target(lib_luckgram_call_tap)
nice_target_sources(lib_luckgram_call_tap ${src_loc}
PRIVATE
    luckgram/calls/luckgram_call_audio_tap.cpp
    luckgram/calls/luckgram_call_audio_tap.h
)
target_include_directories(lib_luckgram_call_tap PUBLIC ${src_loc})
if (CMAKE_VERSION VERSION_GREATER_EQUAL 3.27)
    target_link_libraries(lib_luckgram_call_tap
    PRIVATE
        $<COMPILE_ONLY:desktop-app::external_webrtc>
    )
else()
    # Usage requirements by hand, from external_webrtc and, when it is a
    # wrapper around the exported package target, tg_owt::tg_owt.
    foreach (webrtc_target desktop-app::external_webrtc tg_owt::tg_owt)
        if (TARGET ${webrtc_target})
            target_include_directories(lib_luckgram_call_tap SYSTEM
            PRIVATE
                $<TARGET_PROPERTY:${webrtc_target},INTERFACE_INCLUDE_DIRECTORIES>
            )
            target_compile_definitions(lib_luckgram_call_tap
            PRIVATE
                $<TARGET_PROPERTY:${webrtc_target},INTERFACE_COMPILE_DEFINITIONS>
            )
            target_compile_options(lib_luckgram_call_tap
            PRIVATE
                $<TARGET_PROPERTY:${webrtc_target},INTERFACE_COMPILE_OPTIONS>
            )
        endif()
    endforeach()
endif()
target_link_libraries(Telegram PRIVATE lib_luckgram_call_tap)

# Qt6Network.lib (qdnslookup_win) needs the Windows DNS API; the unified
# build failed with LNK2019 DnsQuery_W / DnsFree / ... A system import
# library, so linking it costs nothing when nothing uses it.
if (WIN32)
    target_link_libraries(Telegram PRIVATE dnsapi)
endif()

# macOS (Apple clang, -O3): wallet/wallet_content.cpp (~490 KB, one function
# of ~1800 lines with many lambdas) did not finish in 3.5 hours on the
# hosted Mac (run 43576736393: 3 cores / 7 GB, swapping hard), so the build
# never got past it. It is an upstream file, so it is not split (that would
# conflict with every upstream merge); instead it is compiled with less
# optimization on macOS only, for good. It is UI code (boxes), not a hot
# path. -D LUCKGRAM_MAC_WALLET_CONTENT_OPT=<flag> picks another flag (CI:
# the repo variable MAC_WALLET_CONTENT_OPT), "none" keeps the normal flags.
if (APPLE)
    set(LUCKGRAM_MAC_WALLET_CONTENT_OPT "-O1" CACHE STRING
        "Optimization flag for wallet/wallet_content.cpp on macOS, none for the normal flags")
    if (NOT LUCKGRAM_MAC_WALLET_CONTENT_OPT STREQUAL ""
        AND NOT LUCKGRAM_MAC_WALLET_CONTENT_OPT STREQUAL "none")
        set_source_files_properties(${src_loc}/wallet/wallet_content.cpp
        PROPERTIES
            COMPILE_OPTIONS "${LUCKGRAM_MAC_WALLET_CONTENT_OPT}"
        )
    endif()
endif()
