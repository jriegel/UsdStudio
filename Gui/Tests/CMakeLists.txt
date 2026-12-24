# (c)2024 Juergen Riegel, mail@juergen-riegel.net

add_executable( UsdStudioGuiTests
	UndoAdapterTests.cpp
)

set_property(TARGET UsdStudioGuiTests PROPERTY CXX_STANDARD 20)
if(WIN32)
	add_compile_definitions(NOMINMAX)
endif()

target_link_libraries(UsdStudioGuiTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::GuiPrivate
	Qt6::Quick
)

set_target_properties(UsdStudioGuiTests       PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME UsdStudioGuiTests COMMAND UsdStudioGuiTests)

if(WIN32)
  # Put the Qt and OpenUSD DLLs next to the test exe so ctest can run it.
  add_custom_command(TARGET UsdStudioGuiTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:UsdStudioGuiTests> $<TARGET_FILE_DIR:UsdStudioGuiTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# UsdStageModel: lazy chunking, filtering, path lookup, live refresh.
add_executable( UsdStageModelTests
	UsdStageModelTests.cpp
)

set_property(TARGET UsdStageModelTests PROPERTY CXX_STANDARD 20)

# Absolute path to the repository test data, normalized to forward slashes.
target_compile_definitions(UsdStageModelTests PRIVATE
	DATA_DIR="${CMAKE_SOURCE_DIR}/Data"
)

target_link_libraries(UsdStageModelTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
)

set_target_properties(UsdStageModelTests       PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME UsdStageModelTests COMMAND UsdStageModelTests)

if(WIN32)
  add_custom_command(TARGET UsdStageModelTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:UsdStageModelTests> $<TARGET_FILE_DIR:UsdStageModelTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# SceneTreeView / BreadcrumbBar: widget-level checks (needs a QApplication
# with the qwindows platform, so it runs on an interactive session only).
add_executable( SceneTreeViewTests
	SceneTreeViewTests.cpp
)

set_property(TARGET SceneTreeViewTests PROPERTY CXX_STANDARD 20)

target_link_libraries(SceneTreeViewTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::Widgets
)

set_target_properties(SceneTreeViewTests       PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME SceneTreeViewTests COMMAND SceneTreeViewTests)

if(WIN32)
  add_custom_command(TARGET SceneTreeViewTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:SceneTreeViewTests> $<TARGET_FILE_DIR:SceneTreeViewTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# HydraCameraController: UE5-style navigation math (Z-up upright camera,
# rotate/dolly, pan, fly, wheel dolly). Headless.
add_executable( CameraNavigationTests
	CameraNavigationTests.cpp
)

set_property(TARGET CameraNavigationTests PROPERTY CXX_STANDARD 20)

target_link_libraries(CameraNavigationTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::Quick
)

set_target_properties(CameraNavigationTests  PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME CameraNavigationTests COMMAND CameraNavigationTests)

if(WIN32)
  add_custom_command(TARGET CameraNavigationTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:CameraNavigationTests> $<TARGET_FILE_DIR:CameraNavigationTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# HydraDefaultLight: runtime proof that the injected default light reaches the
# shipped renderers. Needs a Vulkan device and the deployed Hydra plugin tree,
# so it skips (exit 0) when either is missing.
add_executable( HydraDefaultLightTests
	HydraDefaultLightTests.cpp
)

set_property(TARGET HydraDefaultLightTests PROPERTY CXX_STANDARD 20)

# The runtime probe also opens the shipped Kitchen set, like UsdStageModelTests.
target_compile_definitions(HydraDefaultLightTests PRIVATE
	DATA_DIR="${CMAKE_SOURCE_DIR}/Data")

# Qt6::Gui carries the WrapVulkanHeaders interface, which is where the
# <vulkan/vulkan.h> that hgiVulkan's public headers include comes from.
target_link_libraries(HydraDefaultLightTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
)

# The renderer plugins (hdStorm/hdEmbree) are dlopen'ed, not linked, so the
# app's POST_BUILD deployment of plugin/usd is what makes them findable.
add_dependencies(HydraDefaultLightTests UsdStudio)

set_target_properties(HydraDefaultLightTests  PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME HydraDefaultLightTests COMMAND HydraDefaultLightTests)

if(WIN32)
  add_custom_command(TARGET HydraDefaultLightTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:HydraDefaultLightTests> $<TARGET_FILE_DIR:HydraDefaultLightTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# CliServer: named-pipe remote control, request framing, shared undo history.
add_executable( CliServerTests
	CliServerTests.cpp
)

set_property(TARGET CliServerTests PROPERTY CXX_STANDARD 20)

target_link_libraries(CliServerTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::Network
)
add_dependencies(CliServerTests UsdStudioCmd)
target_compile_definitions(CliServerTests PRIVATE
	USDSTUDIO_CMD_PATH="$<TARGET_FILE:UsdStudioCmd>"
)

set_target_properties(CliServerTests       PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME CliServerTests COMMAND CliServerTests)

if(WIN32)
  add_custom_command(TARGET CliServerTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:CliServerTests> $<TARGET_FILE_DIR:CliServerTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# usdstudio.gui: python selection access over the same stage model + selection
# model the Scene Graph dock uses (headless, so no window is needed).
add_executable( UsdStudioGuiPythonTests
	GuiPythonTests.cpp
)

set_property(TARGET UsdStudioGuiPythonTests PROPERTY CXX_STANDARD 20)

# The example scripts run from the repository (always current, so an edit that
# breaks an example fails here instead of against a stale copy); the Kitchen set
# they load comes from the same source tree.
target_compile_definitions(UsdStudioGuiPythonTests PRIVATE
	SCRIPTS_DIR="${CMAKE_SOURCE_DIR}/Data/Scripts"
	DATA_DIR="${CMAKE_SOURCE_DIR}/Data")

target_link_libraries(UsdStudioGuiPythonTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
)

set_target_properties(UsdStudioGuiPythonTests PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

# The script needs the deployed python runtime (stdlib + pxr bindings).
usdstudio_deploy_python(UsdStudioGuiPythonTests)

add_test(NAME GuiPythonTests COMMAND UsdStudioGuiPythonTests)

if(WIN32)
  add_custom_command(TARGET UsdStudioGuiPythonTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:UsdStudioGuiPythonTests> $<TARGET_FILE_DIR:UsdStudioGuiPythonTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# Python Console dock: prompt semantics (blocks, history, completion) plus the
# document/selection access the console exposes. Widget-level, so it needs a
# QApplication and runs on an interactive session only.
add_executable( PythonConsoleTests
	PythonConsoleTests.cpp
)

set_property(TARGET PythonConsoleTests PROPERTY CXX_STANDARD 20)

target_link_libraries(PythonConsoleTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::Widgets
)

set_target_properties(PythonConsoleTests PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

# The prompt runs the real interpreter, so it needs the deployed runtime.
usdstudio_deploy_python(PythonConsoleTests)

add_test(NAME PythonConsoleTests COMMAND PythonConsoleTests)

if(WIN32)
  add_custom_command(TARGET PythonConsoleTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:PythonConsoleTests> $<TARGET_FILE_DIR:PythonConsoleTests>
    COMMAND_EXPAND_LISTS
  )
endif()

  # SelectionManager: the shared selection truth (pick rules, stage pruning)
  # plus the tree<->manager bridge and camera pick-frustum math. Headless.
  add_executable( SelectionManagerTests
  	SelectionManagerTests.cpp
  )

  set_property(TARGET SelectionManagerTests PROPERTY CXX_STANDARD 20)

  target_link_libraries(SelectionManagerTests PRIVATE
  	UsdStudioGuiLib
  	UsdStudioAppLib
  	Qt6::Core
  	Qt6::Gui
  	Qt6::Quick
  )

  set_target_properties(SelectionManagerTests PROPERTIES
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
            )

  add_test(NAME SelectionManagerTests COMMAND SelectionManagerTests)

  if(WIN32)
    add_custom_command(TARGET SelectionManagerTests POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:SelectionManagerTests> $<TARGET_FILE_DIR:SelectionManagerTests>
      COMMAND_EXPAND_LISTS
    )
  endif()

# Viewport picking: drives the real UsdImagingGLEngine over HgiVulkan and
# checks the exact pickMatrices()+TestIntersection() sequence runPick() uses,
# plus the SetSelected highlight. Skips (exit 0) without Vulkan or plugins.
add_executable( ViewportPickTests
	ViewportPickTests.cpp
)

set_property(TARGET ViewportPickTests PROPERTY CXX_STANDARD 20)

target_link_libraries(ViewportPickTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
)

# hdStorm is dlopen'ed; the app deploys the plugin tree next to the bin.
add_dependencies(ViewportPickTests UsdStudio)

set_target_properties(ViewportPickTests PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME ViewportPickTests COMMAND ViewportPickTests)

if(WIN32)
  add_custom_command(TARGET ViewportPickTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:ViewportPickTests> $<TARGET_FILE_DIR:ViewportPickTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# Properties dock data layer: section building, value text round-trips,
# authored/editable flags. Headless.
add_executable( PropertyPanelTests
	PropertyPanelTests.cpp
)

set_property(TARGET PropertyPanelTests PROPERTY CXX_STANDARD 20)

target_link_libraries(PropertyPanelTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
)

set_target_properties(PropertyPanelTests PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME PropertyPanelTests COMMAND PropertyPanelTests)

if(WIN32)
  add_custom_command(TARGET PropertyPanelTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:PropertyPanelTests> $<TARGET_FILE_DIR:PropertyPanelTests>
    COMMAND_EXPAND_LISTS
  )
endif()

# Properties dock widget: section rebuilds and the commit request signals
# (attr.set / attr.clear). Widget-level, needs a QApplication.
add_executable( PropertyDockTests
	PropertyDockTests.cpp
)

set_property(TARGET PropertyDockTests PROPERTY CXX_STANDARD 20)

target_link_libraries(PropertyDockTests PRIVATE
	UsdStudioGuiLib
	UsdStudioAppLib
	Qt6::Core
	Qt6::Gui
	Qt6::Widgets
)

set_target_properties(PropertyDockTests PROPERTIES
          ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
          )

add_test(NAME PropertyDockTests COMMAND PropertyDockTests)

if(WIN32)
  add_custom_command(TARGET PropertyDockTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:PropertyDockTests> $<TARGET_FILE_DIR:PropertyDockTests>
    COMMAND_EXPAND_LISTS
  )
endif()
