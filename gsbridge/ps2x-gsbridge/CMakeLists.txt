# ps2x-gsbridge: PCSX2-GS als gemeinsame Bibliothek fuer den nativen Port (nur ps2xgs_* exportiert)
add_library(ps2xgs SHARED Bridge.cpp)
target_include_directories(ps2xgs PRIVATE "${CMAKE_BINARY_DIR}/common/include" "${CMAKE_SOURCE_DIR}/pcsx2")
if(WIN32)
	# Windows: libps2xgs.dll, Exporte per __declspec(dllexport) (PS2XGS_API), Fenster ueber Win32
	target_link_libraries(ps2xgs PRIVATE PCSX2_FLAGS PCSX2 SDL3::SDL3)
	set_target_properties(ps2xgs PROPERTIES PREFIX "lib" OUTPUT_NAME "ps2xgs")
else()
	target_link_libraries(ps2xgs PRIVATE PCSX2_FLAGS PCSX2 SDL3::SDL3 X11)
	set_target_properties(ps2xgs PROPERTIES CXX_VISIBILITY_PRESET hidden C_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
	target_link_options(ps2xgs PRIVATE "-Wl,--exclude-libs,ALL")
endif()

# 16 Dec 2026 (bridge 168): zero copy picture path on Linux (the own renderer writes its picture into Vulkan memory shared
# with PCSX2's device; measured: GL thread -20 %, present -74 %, whole game -8.5 % CPU). Its Vulkan half is in pcsx2_ps2x.patch.
if(NOT WIN32 AND NOT APPLE)
	target_compile_definitions(ps2xgs PRIVATE PS2X_NULLKOPIE_BAUEN)
endif()
