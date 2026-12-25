add_library(sailframe_ui STATIC window.cpp panel.cpp autostart.cpp harbor_video.cpp backdrop.cpp trust_dialog.cpp glass_popups.cpp tray.cpp)
target_compile_features(sailframe_ui PUBLIC cxx_std_17)
target_link_libraries(sailframe_ui PRIVATE gdiplus shlwapi comctl32 comdlg32 wtsapi32 shell32 advapi32 ole32 oleaut32 taskschd mfplat mfreadwrite mfuuid msimg32 dwmapi)
# Win32 resources must be part of the executable, not the static archive.
configure_file(sailframe.rc.in sailframe.rc @ONLY)
target_sources(sailframe_ui INTERFACE "${CMAKE_CURRENT_BINARY_DIR}/sailframe.rc")
