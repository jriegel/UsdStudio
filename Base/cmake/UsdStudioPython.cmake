# (c)2026 Juergen Riegel, mail@juergen-riegel.net
#
# Deploys the python runtime next to an executable, so that
#   * scripts can run inside the application,
#   * the OpenUSD python bindings (pxr) can be imported, and
#   * 'pip install' has an application owned site-packages folder to write into.
#
# The interpreter used is the one OpenUSD was built against (pxrConfig.cmake
# requires Python3 3.13 EXACT), which is also the only ABI the prebuilt pxr
# extension modules can load. See Build.md.

if(DEFINED USDSTUDIO_PYTHON_DEPLOY_INCLUDED)
    return()
endif()
set(USDSTUDIO_PYTHON_DEPLOY_INCLUDED TRUE)

find_package(Python3 REQUIRED COMPONENTS Interpreter Development)

# Folder holding pxr/ inside the OpenUSD installation. The Windows build
# (build_usd.py defaults) uses lib/site-packages, the Linux build is driven by
# ThirdParty/BuildUsd.sh with --python-install-dir lib/python.
function(usdstudio_pxr_site_packages out)
    foreach(candidate
            "${OPENUSD_ROOT}/lib/site-packages"
            "${OPENUSD_ROOT}/lib/python")
        if(EXISTS "${candidate}/pxr")
            set(${out} "${candidate}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    set(${out} "" PARENT_SCOPE)
endfunction()

function(usdstudio_deploy_python target)
    if(NOT Python3_EXECUTABLE)
        message(WARNING "No python interpreter: ${target} will not ship a python runtime")
        return()
    endif()

    usdstudio_pxr_site_packages(PXR_SITE_PACKAGES)
    if(NOT PXR_SITE_PACKAGES)
        message(WARNING "No pxr python bindings below ${OPENUSD_ROOT}: "
                        "'import pxr.Usd' will not work in ${target}")
    endif()

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/Base/cmake/DeployPython.py"
            --out "$<TARGET_FILE_DIR:${target}>"
            --pxr-site-packages "${PXR_SITE_PACKAGES}"
        COMMENT "Deploying the python runtime for ${target}"
        VERBATIM)

    # On Linux/macOS the deployed libpython is found through the run path.
    if(NOT WIN32)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH
                     "$<TARGET_FILE_DIR:${target}>/python")
    endif()

    message(STATUS "python runtime will be deployed for ${target}")
endfunction()
