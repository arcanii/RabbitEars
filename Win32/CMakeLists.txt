# SPDX-License-Identifier: GPL-3.0-or-later
#
# Win32/ — the Windows app: the WinHTTP/known-folder platform layer, the headless
# CLI, and the Direct2D GUI. Consumes RabbitEarsCore from ../common.

# ---------------------------------------------------------------------------
# RabbitEarsPlatformWin — the Windows platform layer the core deliberately
# excludes: WinHTTP download (Http.cpp) + the %LOCALAPPDATA% db path (Paths.cpp,
# which implements Database::defaultDbPath) + a named time zone's offset (TimeZone.cpp — catch-up
# URLs; it implements the seam ../common/platform/TimeZone.h, which mac implements too) + agent control's
# named pipe (McpPipe.cpp — docs/AGENT_CONTROL.md; the server the app runs, the client the relay uses).
# Linked by the CLI, the GUI and the rabbitears-mcp relay. The macOS peers are ../mac/platform/*. Log-credential masking
# (platform/UrlRedact.{h,cpp}, platform/LogSecrets.h) moved to ../common/platform — it is pure,
# and the mac log sink uses it too; the same "platform/…" include names still resolve.
# ---------------------------------------------------------------------------
add_library(RabbitEarsPlatformWin STATIC
  platform/Http.cpp
  platform/McpPipe.cpp
  platform/Paths.cpp
  platform/TimeZone.cpp)
target_link_libraries(RabbitEarsPlatformWin PUBLIC RabbitEarsCore shell32 ole32 winhttp advapi32)
# Win32/ as an include root: for this library's own sources (platform/TimeZone.h and HttpProgress.h
# moved to ../common/platform — seams both platforms implement) and, PUBLIC, for the CLI. The GUI targets add it too.
target_include_directories(RabbitEarsPlatformWin PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

# ---------------------------------------------------------------------------
# RabbitEarsCli — headless test/inspection tool for the core (--selftest).
# XtreamRecon.cpp is a deliberately self-contained, deletable probe (--xtream) for
# gate 1 of the VOD epic — it is NOT the production JSON path. See its header.
# ---------------------------------------------------------------------------
# The TV Guide's row build (ui/GuideModel), the provider sync's catch-up decisions (ui/CatchupSync)
# and the photoreal cell looks' rasteriser (ui/PhotoCells — pixels only, no GDI) moved to
# ../common/ui — the mac app uses all three; --selftest/--guidebench reach them there.
add_executable(RabbitEarsCli cli/RabbitEarsCli.cpp cli/XtreamRecon.cpp)
target_link_libraries(RabbitEarsCli PRIVATE RabbitEarsPlatformWin)
add_test(NAME selftest COMMAND RabbitEarsCli --selftest)  # peer of mac/'s selftest

# ---------------------------------------------------------------------------
# rabbitears-mcp — the stdio MCP server an AI agent's client launches (docs/AGENT_CONTROL.md): it answers
# initialize / tools/list itself and forwards tool calls to the running app over its named pipe
# (platform/McpPipe). Built ALWAYS — it needs no libVLC — and, like every target here, into build/Win32,
# so it lands beside RabbitEars.exe, where the app's "Copy Claude Code Setup Command" and the installer
# expect it. The peer of mac/'s rabbitears-mcp.
# ---------------------------------------------------------------------------
add_executable(rabbitears-mcp tools/McpRelay.cpp)
target_include_directories(rabbitears-mcp PRIVATE "${CMAKE_BINARY_DIR}/generated")  # version.h
target_link_libraries(rabbitears-mcp PRIVATE RabbitEarsPlatformWin)

# ---------------------------------------------------------------------------
# RabbitEars — the Win32 GUI app. Gated behind RABBITEARS_BUILD_GUI because it
# provisions libVLC (a ~130 MB NuGet download at configure time). See
# cmake/LibVlc.cmake.
# ---------------------------------------------------------------------------
if(RABBITEARS_BUILD_GUI)
  enable_language(RC)  # the .rc resource compiler — Windows-only, GUI-only
  list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
  include(LibVlc)
  rabbitears_provision_libvlc()
  if(NOT LIBVLC_FOUND)
    message(FATAL_ERROR "RABBITEARS_BUILD_GUI is ON but libVLC could not be provisioned.")
  endif()

  # WinSparkle (auto-update) — vendored prebuilt DLL/lib/header (WinSparkle 0.9.3,
  # official release binaries). Same appcast/EdDSA scheme; see Win32/platform/Updater.cpp.
  # Vendored for BOTH x64 and ARM64 under third_party/winsparkle/{lib,bin}/{x64,arm64};
  # the slice is picked by the compiler TARGET arch, mirroring LibVlc.cmake — key on
  # CMAKE_CXX_COMPILER_ARCHITECTURE_ID, NOT CMAKE_SYSTEM_PROCESSOR (the HOST, which is
  # ARM64 even for an emulated x64 build). Default ON — every release ships auto-update.
  option(RABBITEARS_UPDATER "Build with WinSparkle auto-update (x64 + ARM64 vendored)" ON)
  if(RABBITEARS_UPDATER)
    if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "ARM64")
      set(_ws_arch "arm64")
    else()
      set(_ws_arch "x64")
    endif()
    set(WS_DIR "${CMAKE_SOURCE_DIR}/third_party/winsparkle")
    add_library(WinSparkle SHARED IMPORTED)
    set_target_properties(WinSparkle PROPERTIES
      IMPORTED_IMPLIB "${WS_DIR}/lib/${_ws_arch}/WinSparkle.lib"
      IMPORTED_LOCATION "${WS_DIR}/bin/${_ws_arch}/WinSparkle.dll"
      INTERFACE_INCLUDE_DIRECTORIES "${WS_DIR}/include")
  endif()

  add_executable(RabbitEars WIN32
    WinMain.cpp
    ui/AgentControl.cpp
    ui/MainWindow.cpp
    ui/MainWindowChrome.cpp
    ui/MainWindowCommands.cpp
    ui/MainWindowData.cpp
    ui/MainWindowDock.cpp
    ui/ChannelGridControl.cpp
    ui/EpgGuideControl.cpp
    ui/EpgStore.cpp
    ui/BufferMeter.cpp
    ui/MiniMeter.cpp
    ui/VuDial.cpp
    ui/DeadLinkSweep.cpp
    ui/VodSync.cpp
    ui/MeterBridge.cpp
    ui/MeterLabels.cpp
    ui/Dialogs.cpp
    ui/Splash.cpp
    ui/VlcEngine.cpp
    ui/VlcPlayer.cpp
    audio/SpectrumTap.cpp
    platform/Log.cpp
    platform/PowerPolicy.cpp
    platform/Updater.cpp
    platform/WakeScheduler.cpp
    "${CMAKE_SOURCE_DIR}/packaging/RabbitEars.rc")
  # Generate the app manifest + the Inno installer's version define from APP_VERSION
  # (cmake/AppVersion.cmake) into build/generated/, so both derive from the single source of truth
  # alongside version.h. The manifest is found by the .rc via the generated/ RC include path (below);
  # version.iss is #included by packaging/installer.iss (via scripts/build-installer.cmd).
  configure_file("${CMAKE_SOURCE_DIR}/packaging/app.manifest.in"
                 "${CMAKE_BINARY_DIR}/generated/app.manifest" @ONLY)
  configure_file("${CMAKE_SOURCE_DIR}/packaging/version.iss.in"
                 "${CMAKE_BINARY_DIR}/generated/version.iss" @ONLY)
  # The .rc pulls in the generated app.manifest + version.h, app.ico, and the About/splash PNGs —
  # declare them so editing any forces a .res rebuild (RC dependency scanning misses these).
  set_source_files_properties("${CMAKE_SOURCE_DIR}/packaging/RabbitEars.rc" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/generated/app.manifest;${CMAKE_BINARY_DIR}/generated/version.h;${CMAKE_SOURCE_DIR}/packaging/app.ico;${CMAKE_SOURCE_DIR}/art/RabbitEars3.png;${CMAKE_SOURCE_DIR}/art/RabbitEars_logo.png;${CMAKE_SOURCE_DIR}/art/BadAss_RabbitEars.png")
  target_include_directories(RabbitEars PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"        # Win32/ — for ui/*.h, audio/*.h, resource.h
    ${LIBVLC_INCLUDE_DIR}
    "${CMAKE_BINARY_DIR}/generated")     # version.h + the .rc's #include "version.h" / app.manifest
  target_link_directories(RabbitEars PRIVATE ${LIBVLC_LIB_DIR})
  if(RABBITEARS_UPDATER)
    target_compile_definitions(RabbitEars PRIVATE RABBITEARS_HAVE_WINSPARKLE)
  endif()
  target_link_libraries(RabbitEars PRIVATE
    RabbitEarsCore RabbitEarsPlatformWin ${LIBVLC_LIBS}
    $<$<BOOL:${RABBITEARS_UPDATER}>:WinSparkle>
    comctl32 comdlg32 dwmapi uxtheme gdi32 gdiplus shell32 user32 kernel32 ole32 version
    d2d1 dwrite windowscodecs winhttp mmdevapi)
  if(MSVC)
    target_link_options(RabbitEars PRIVATE /MANIFEST:NO)  # manifest is embedded via the .rc
  endif()

  # -------------------------------------------------------------------------
  # RabbitEarsRender — headless render tool for visual work (photoreal Phase 0). Renders every
  # meter look x kind, the buffer tank and (theme engine ON) the skinned transport strip to PNG by
  # driving the meters' REAL WndProc/paint code on hidden windows; never shows a window and never
  # touches the user's library. It compiles MiniMeter.cpp / BufferMeter.cpp (and, below, the skin
  # sources) a second time — they are GUI translation units, not a library. No libVLC, no .rc.
  # Usage + what it cannot show: Win32/render/RabbitEarsRender.cpp and Win32/docs/PHOTOREAL.md.
  # -------------------------------------------------------------------------
  add_executable(RabbitEarsRender
    render/RabbitEarsRender.cpp
    ui/MiniMeter.cpp
    ui/VuDial.cpp
    ui/BufferMeter.cpp
    ui/MeterLabels.cpp)
  target_include_directories(RabbitEarsRender PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_BINARY_DIR}/generated")
  target_link_libraries(RabbitEarsRender PRIVATE
    RabbitEarsCore miniz user32 gdi32 gdiplus dwmapi uxtheme ole32 shell32 advapi32 d2d1 dwrite)

  # -------------------------------------------------------------------------
  # Theme-engine (0.2.x) — the Direct2D-on-D3D11 + HLSL skin renderer, gated
  # behind RABBITEARS_THEME_ENGINE (nested here: it needs the GUI). Phase-1
  # spike = the transport-strip underglow surface. HLSL is compiled OFFLINE by
  # fxc to .cso and embedded as C byte arrays (bin2h.cmake) so the /MT no-redist
  # app ships no d3dcompiler_47.dll and no loose .cso. See docs/THEME_ENGINE.md.
  # -------------------------------------------------------------------------
  if(RABBITEARS_THEME_ENGINE)
    find_program(FXC_EXECUTABLE NAMES fxc
      HINTS "$ENV{WindowsSdkVerBinPath}x64" "$ENV{WindowsSdkDir}bin/x64")
    if(NOT FXC_EXECUTABLE)
      message(FATAL_ERROR "RABBITEARS_THEME_ENGINE needs fxc (Windows SDK) — not found. "
                          "Build from a Developer prompt (scripts/build.cmd runs vcvars).")
    endif()
    set(_skin_hlsl "${CMAKE_CURRENT_SOURCE_DIR}/ui/skin/shaders/underglow.hlsl")
    set(_skin_gen  "${CMAKE_BINARY_DIR}/generated/shaders")
    set(_bin2h     "${CMAKE_CURRENT_SOURCE_DIR}/ui/skin/bin2h.cmake")
    file(MAKE_DIRECTORY "${_skin_gen}")
    set(_skin_shader_headers "")
    foreach(_sh "VSMain:vs_4_0:underglow_vs" "PSMain:ps_4_0:underglow_ps" "PSEdge:ps_4_0:edgeglow_ps")
      string(REPLACE ":" ";" _p "${_sh}")
      list(GET _p 0 _entry)
      list(GET _p 1 _profile)
      list(GET _p 2 _var)
      add_custom_command(
        OUTPUT "${_skin_gen}/${_var}.h"
        COMMAND "${FXC_EXECUTABLE}" /nologo /T ${_profile} /E ${_entry}
                /Fo "${_skin_gen}/${_var}.cso" "${_skin_hlsl}"
        COMMAND "${CMAKE_COMMAND}" -DIN=${_skin_gen}/${_var}.cso -DOUT=${_skin_gen}/${_var}.h
                -DVAR=${_var} -P "${_bin2h}"
        DEPENDS "${_skin_hlsl}" "${_bin2h}"
        COMMENT "fxc ${_entry} (${_profile}) -> ${_var}.h"
        VERBATIM)
      list(APPEND _skin_shader_headers "${_skin_gen}/${_var}.h")
    endforeach()
    add_custom_target(RabbitEarsShaders DEPENDS ${_skin_shader_headers})
    add_dependencies(RabbitEars RabbitEarsShaders)  # generate the headers before compiling

    target_sources(RabbitEars PRIVATE ui/skin/SkinDevice.cpp ui/skin/SkinStrip.cpp)
    target_compile_definitions(RabbitEars PRIVATE RABBITEARS_THEME_ENGINE)
    target_include_directories(RabbitEars PRIVATE "${_skin_gen}")  # generated shader headers
    target_link_libraries(RabbitEars PRIVATE d3d11 dxgi dxguid)
    # The render tool draws the same GPU strip, so it needs the same sources + shader headers.
    add_dependencies(RabbitEarsRender RabbitEarsShaders)
    target_sources(RabbitEarsRender PRIVATE ui/skin/SkinDevice.cpp ui/skin/SkinStrip.cpp)
    target_compile_definitions(RabbitEarsRender PRIVATE RABBITEARS_THEME_ENGINE)
    target_include_directories(RabbitEarsRender PRIVATE "${_skin_gen}")
    target_link_libraries(RabbitEarsRender PRIVATE d3d11 dxgi dxguid)
    message(STATUS "RabbitEars: theme-engine spike ENABLED (Direct2D-on-D3D11 + HLSL underglow).")
  endif()

  # Deploy the libVLC runtime next to the exe: the two DLLs + the whole plugins/
  # tree (libVLC auto-discovers plugins relative to libvlc.dll).
  foreach(_dll ${LIBVLC_DLLS})
    add_custom_command(TARGET RabbitEars POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${LIBVLC_LIB_DIR}/${_dll}" "$<TARGET_FILE_DIR:RabbitEars>"
      COMMENT "Copying ${_dll} next to RabbitEars.exe")
  endforeach()
  add_custom_command(TARGET RabbitEars POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${LIBVLC_PLUGINS_DIR}" "$<TARGET_FILE_DIR:RabbitEars>/plugins"
    COMMENT "Copying libVLC plugins/ next to RabbitEars.exe")
  if(RABBITEARS_UPDATER)
    add_custom_command(TARGET RabbitEars POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${WS_DIR}/bin/${_ws_arch}/WinSparkle.dll" "$<TARGET_FILE_DIR:RabbitEars>"
      COMMENT "Copying WinSparkle.dll (${_ws_arch}) next to RabbitEars.exe")
  endif()
endif()
