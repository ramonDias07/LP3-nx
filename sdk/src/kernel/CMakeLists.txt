set(REXKERNEL_SOURCES
    kernel_init.cpp

    # XAM subsystem - provides __imp__Xam* symbols
    xam/xam_module.cpp
    xam/xam_avatar.cpp
    xam/xam_content.cpp
    xam/xam_content_aggregate.cpp
    xam/xam_content_device.cpp
    xam/xam_debug.cpp
    xam/xam_enum.cpp
    xam/xam_info.cpp
    xam/xam_input.cpp
    xam/xam_locale.cpp
    xam/xam_msg.cpp
    xam/xam_net.cpp
    xam/xam_notify.cpp
    xam/xam_nui.cpp
    xam/xam_party.cpp
    xam/xam_task.cpp
    xam/xam_ui.cpp
    xam/xam_ui_switch.cpp
    xam/xam_user.cpp
    xam/xam_video.cpp
    xam/xam_voice.cpp
    xam/xam_misc.cpp
    xam/apps/xam_app.cpp
    xam/apps/xgi_app.cpp
    xam/apps/xlivebase_app.cpp
    xam/apps/xmp_app.cpp
    # lp3-nx netplay (2026-12-03): Xenia-WebServices client, ported from Xenia Canary Netplay
    xam/netplay/xlive_api.cpp
    xam/netplay/xsession.cpp
    xam/netplay/upnp.cpp

    # XBDM subsystem - provides __imp__Xbdm* symbols
    xbdm/xbdm_module.cpp
    xbdm/xbdm_misc.cpp

    # xboxkrnl exports - provides __imp__ symbols for generated code
    # xboxkrnl/cert_monitor.cpp    # TODO: Translate JIT methods for AOT
    # xboxkrnl/debug_monitor.cpp   # TODO: Translate JIT methods for AOT
    xboxkrnl/xboxkrnl_crypt.cpp
    xboxkrnl/xboxkrnl_debug.cpp
    xboxkrnl/xboxkrnl_error.cpp
    xboxkrnl/xboxkrnl_hal.cpp
    xboxkrnl/xboxkrnl_hid.cpp
    xboxkrnl/xboxkrnl_io.cpp
    xboxkrnl/xboxkrnl_io_info.cpp
    xboxkrnl/xboxkrnl_memory.cpp
    xboxkrnl/xboxkrnl_misc.cpp
    xboxkrnl/xboxkrnl_module.cpp
    xboxkrnl/xboxkrnl_modules.cpp
    xboxkrnl/xboxkrnl_ob.cpp
    xboxkrnl/xboxkrnl_rtl.cpp
    xboxkrnl/xboxkrnl_strings.cpp
    xboxkrnl/xboxkrnl_threading.cpp
    xboxkrnl/xboxkrnl_usbcam.cpp  # peggle1-nx (2026-10-21): Peggle imports the XUsbcam* functions (Xbox Live Vision); "not connected"
    xboxkrnl/xboxkrnl_video.cpp
    xboxkrnl/xboxkrnl_xconfig.cpp
    xboxkrnl/xboxkrnl_timezone.cpp  # renut-ultimate (2026-11-16, port 147): tw2de_nx's, xconfig_host_time_zone
    xboxkrnl/xboxkrnl_audio.cpp
    xboxkrnl/xboxkrnl_audio_xma.cpp

    crt/heap.cpp
    crt/file.cpp
    crt/memory.cpp
    crt/string.cpp
    crt/threading.cpp
)

list(TRANSFORM REXKERNEL_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
target_sources(rexruntime PRIVATE ${REXKERNEL_SOURCES})

target_link_libraries(rexruntime PRIVATE o1heap rexcore rexfilesystem rexui rexaudio rexinput imgui)

# lp3-nx netplay (2026-12-03): nlohmann JSON (header only, from inja) and, on Switch, libcurl (HTTP, and HTTPS through
# the libnx ssl service backend: the system's own CA list). t84 (2026-12-08): miniupnpc 2.3.3 for UPnP forwarding.
# The PC build has no HTTP client: netplay logs that and stays idle.
target_include_directories(rexruntime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../thirdparty/inja/third_party/include")
if(REXGLUE_PLATFORM_SWITCH)
    target_include_directories(rexruntime PRIVATE "${DEVKITPRO}/portlibs/switch/include")
    set(LP3_MINIUPNPC "${CMAKE_CURRENT_SOURCE_DIR}/../../thirdparty/miniupnpc")
    add_library(lp3_miniupnpc STATIC
        ${LP3_MINIUPNPC}/src/addr_is_reserved.c ${LP3_MINIUPNPC}/src/connecthostport.c
        ${LP3_MINIUPNPC}/src/igd_desc_parse.c ${LP3_MINIUPNPC}/src/minisoap.c ${LP3_MINIUPNPC}/src/minissdpc.c
        ${LP3_MINIUPNPC}/src/miniupnpc.c ${LP3_MINIUPNPC}/src/miniwget.c ${LP3_MINIUPNPC}/src/minixml.c
        ${LP3_MINIUPNPC}/src/portlistingparse.c ${LP3_MINIUPNPC}/src/receivedata.c
        ${LP3_MINIUPNPC}/src/upnpcommands.c ${LP3_MINIUPNPC}/src/upnpdev.c ${LP3_MINIUPNPC}/src/upnperrors.c
        ${LP3_MINIUPNPC}/src/upnpreplyparse.c)
    target_include_directories(lp3_miniupnpc PUBLIC "${LP3_MINIUPNPC}/include"
        PRIVATE "${LP3_MINIUPNPC}/src" "${LP3_MINIUPNPC}/switch" "${DEVKITPRO}/libnx/include")
    target_compile_definitions(lp3_miniupnpc PRIVATE __SWITCH__ MINIUPNPC_SET_SOCKET_TIMEOUT MINIUPNPC_GET_SRC_ADDR
        _BSD_SOURCE _DEFAULT_SOURCE)
    target_compile_options(lp3_miniupnpc PRIVATE -include "${LP3_MINIUPNPC}/switch/switch_compat.h")
    target_include_directories(rexruntime PRIVATE "${LP3_MINIUPNPC}/include")
    target_link_libraries(rexruntime PRIVATE lp3_miniupnpc "${DEVKITPRO}/portlibs/switch/lib/libcurl.a" z nx)
endif()
