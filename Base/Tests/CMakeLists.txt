# (c)2026 Juergen Riegel, mail@juergen-riegel.net

add_executable(UsdStudioBaseTests
    PythonEngineTests.cpp
)
target_link_libraries(UsdStudioBaseTests PRIVATE
    UsdStudioBaseLib
)
target_compile_definitions(UsdStudioBaseTests PRIVATE
    DATA_DIR="${CMAKE_SOURCE_DIR}/Data"
)
set_target_properties(UsdStudioBaseTests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# The test drives a real interpreter, so it needs the deployed runtime.
usdstudio_deploy_python(UsdStudioBaseTests)

if (WIN32)
    add_custom_command(TARGET UsdStudioBaseTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:UsdStudioBaseTests>
            $<TARGET_FILE_DIR:UsdStudioBaseTests>
        COMMAND_EXPAND_LISTS
    )
endif()

enable_testing()
add_test(NAME BaseTests COMMAND UsdStudioBaseTests)
set_tests_properties(BaseTests PROPERTIES
    WORKING_DIRECTORY "$<TARGET_FILE_DIR:UsdStudioBaseTests>"
)
