# SPDX-License-Identifier: GPL-3.0-or-later
#
# common/ — the platform-neutral engine, compiled by BOTH the Windows and macOS
# apps. Pure C++; links only sqlite3. No UI, no HTTP, no OS-specific paths —
# those live in the per-platform layers (../Win32/platform, ../mac/platform).
#
# The PUBLIC include dir is this directory, so any consumer that links
# RabbitEarsCore resolves "core/..", "db/..", "models/..", "platform/<seam>.h",
# and "ui/DockLayout.h" from here.
add_library(RabbitEarsCore STATIC
  core/DeadLinkCheck.cpp       # pure dead-link verdict logic (beta) — unit-tested headlessly
  core/Gzip.cpp       # gunzip `.xml.gz` EPG feeds via vendored miniz — unit-tested headlessly
  core/Json.cpp       # JSON reader for the Xtream player_api client — unit-tested headlessly
  core/XtreamClient.cpp  # pure Xtream player_api response -> model mapping — unit-tested
  core/M3uParser.cpp
  core/M3uWriter.cpp  # M3U exporter symmetric with the parser (favourites export) — unit-tested
  core/PowerPolicy.cpp         # pure wake-timer preflight decision core — unit-tested headlessly
  core/RecordingRules.cpp      # pure EPG->schedule rule expander (series recording) — unit-tested
  core/Strings.cpp             # pure i18n catalog (en/ja) — completeness + parity unit-tested
  core/RecordingScheduler.cpp  # pure recording-scheduler decision core — unit-tested headlessly
  core/UrlCanon.cpp   # one canonical spelling for a stream URL (dedupe) — unit-tested headlessly
  core/XmltvParser.cpp  # XMLTV EPG parser — unit-tested headlessly
  platform/UrlRedact.cpp  # mask provider logins in the log (both log sinks) — unit-tested headlessly
  mcp/JsonWriter.cpp  # agent control (MCP): the JSON writer core/Json.h leaves out — unit-tested
  mcp/McpServer.cpp   # agent control: MCP/JSON-RPC message layer, transport-free — unit-tested
  mcp/McpTools.cpp    # agent control: the tool table + each tool against AppControl — unit-tested
  db/Database.cpp
  ui/DockLayout.cpp   # pure layout-tree logic (no HWNDs) — unit-tested headlessly
  ui/GuideModel.cpp   # the TV Guide's rows + coverage counts from the DB (both GUIs) — unit-tested
  ui/CatchupSync.cpp  # the provider sync's catch-up decisions (both apps; needs platform/TimeZone) — unit-tested
  ui/Skin.cpp         # shared skin model + codecs (theme engine) — unit-tested headlessly
  ui/GlassMask.cpp    # pure "glass cover" mask math for the meters — unit-tested headlessly
  ui/PhotoCells.cpp   # the photoreal cell looks' rasteriser (pixels only; both apps) — unit-tested
  ui/VuLamp.cpp       # pure VU dial illumination math — unit-tested headlessly
  ui/VideoGrid.cpp)   # pure multi-pane video layout (split/PIP) — unit-tested headlessly
target_include_directories(RabbitEarsCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# miniz is PRIVATE: only Gzip.cpp needs its header; consumers never see it.
target_link_libraries(RabbitEarsCore PUBLIC sqlite3 PRIVATE miniz)
