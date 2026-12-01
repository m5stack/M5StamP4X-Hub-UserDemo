cmake_minimum_required(VERSION 3.16)

set(PROJECT_VER "0.1.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(stamp4x_hub)

set(_hosted "${CMAKE_SOURCE_DIR}/managed_components/espressif__esp_hosted/host/drivers/transport/transport_drv.c")
if(EXISTS "${_hosted}")
    file(READ "${_hosted}" _hosted_src)
    string(FIND "${_hosted_src}" "HUB_ALLOW_SLAVE_MISMATCH" _hosted_patched)
    if(_hosted_patched EQUAL -1)
        string(REPLACE
            "g_h.funcs->_h_sleep(10);\n\t\tassert(0!=0);"
            "g_h.funcs->_h_sleep(10);\n\t\t/* HUB_ALLOW_SLAVE_MISMATCH */\n\t\tESP_LOGW(TAG, \"slave chip differs from build target; continuing\");"
            _hosted_src "${_hosted_src}")
        file(WRITE "${_hosted}" "${_hosted_src}")
        message(STATUS "Patched esp_hosted slave chip check")
    endif()
endif()
