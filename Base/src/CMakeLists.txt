# (c)2026 Juergen Riegel, mail@juergen-riegel.net

add_library(UsdStudioBaseLib STATIC
    Private/Python/PythonEngine.cpp
    Private/Python/PythonRepl.cpp
)

target_include_directories(UsdStudioBaseLib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/Public
)

target_compile_features(UsdStudioBaseLib PUBLIC cxx_std_20)
target_link_libraries(UsdStudioBaseLib PUBLIC Python3::Python)
