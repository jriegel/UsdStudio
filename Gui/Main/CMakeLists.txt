# (c)2024 Juergen Riegel, mail@juergen-riegel.net

set(MAIN_SRC
  main.cpp
)
if(WIN32)
  list(APPEND MAIN_SRC resource.rc)
endif()
source_group("UsdStudio" FILES ${ENGVIEWER_SRC})


# Tell CMake to create the UsdStudio executable
add_executable(UsdStudio ${MAIN_SRC}  )

# The vcpkg "usd" port puts a *different* pxr version into
# vcpkg_installed/x64-windows/include, and the Qt targets' include dirs come
# first on this target's path. Pin our OpenUSD ahead of them so the exe cannot
# compile against one pxr version while linking against another.
target_include_directories(UsdStudio PRIVATE BEFORE "${OPENUSD_ROOT}/include")

add_dependencies(UsdStudio 
	UsdStudioGuiLib
	#Python3::InterpreterMultiConfig
)

# Ship the python runtime (interpreter stdlib, pxr bindings, app-owned
# site-packages for 'pip install') and the example scripts next to the app:
#   bin/<config>/python      - the interpreter OpenUSD was built against
#   bin/<config>/scripts     - copied from Data/Scripts, run via File menu
usdstudio_deploy_python(UsdStudio)
add_custom_command(TARGET UsdStudio POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${CMAKE_SOURCE_DIR}/Data/Scripts" "$<TARGET_FILE_DIR:UsdStudio>/scripts"
	VERBATIM)

set_property(TARGET UsdStudio PROPERTY CXX_STANDARD 20)
if(WIN32)
	message("Building for Windows: disabling min/max macros from minwin.h which collide with OpenUSD max member function in robin_growth_policy.h")
	add_compile_definitions(NOMINMAX)
endif()

target_link_libraries(UsdStudio 
		Qt::Widgets 
		Qt::QuickWidgets 
		UsdStudioGuiLib 
		UsdStudioOpenUSD
) 

  set_target_properties(UsdStudio       PROPERTIES 
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

if(WIN32)
  file(GLOB OPENUSD_PLUGIN_DLLS "${OPENUSD_ROOT}/lib/usd_*.dll")
  # Plugin DLLs are dlopen'ed by the plug system, so their own third-party
  # dependencies are invisible to $<TARGET_RUNTIME_DLLS>. Those live in the
  # OpenUSD bin dir (embree4.dll for hdEmbree, the TBB malloc helpers, ...).
  file(GLOB OPENUSD_PLUGIN_DEP_DLLS
    "${OPENUSD_ROOT}/bin/embree*.dll"
    "${OPENUSD_ROOT}/bin/tbbmalloc*.dll")
  add_custom_command(TARGET UsdStudio POST_BUILD
    COMMAND $<TARGET_FILE:Qt6::windeployqt>
      $<IF:$<CONFIG:Debug>,--debug,--release>
      --no-translations --no-compiler-runtime
      --qmldir "${CMAKE_CURRENT_SOURCE_DIR}/../Src/Private"
      $<TARGET_FILE:UsdStudio>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:UsdStudio> $<TARGET_FILE_DIR:UsdStudio>
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${OPENUSD_ROOT}/lib/usd" "$<TARGET_FILE_DIR:UsdStudio>/usd"
    # Scene-index/renderer plugin DLLs (hdGp etc.) that are not link-time
    # dependencies live in the OpenUSD lib dir; the plug system resolves
    # their LibraryPath relative to the copied plugin tree under usd/.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${OPENUSD_PLUGIN_DLLS} "$<TARGET_FILE_DIR:UsdStudio>"
    # Third-party DLLs pulled in by the plugin DLLs (embree4.dll for hdEmbree).
    # Without them Windows refuses to load the plugin and Hydra reports
    # "No renderer plugins found!".
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      ${OPENUSD_PLUGIN_DEP_DLLS} "$<TARGET_FILE_DIR:UsdStudio>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${OPENUSD_ROOT}/plugin/usd" "$<TARGET_FILE_DIR:UsdStudio>/../plugin/usd"
    COMMAND_EXPAND_LISTS
    VERBATIM
  )
endif()
