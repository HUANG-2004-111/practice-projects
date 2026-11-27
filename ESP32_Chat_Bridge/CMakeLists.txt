cmake_minimum_required(VERSION 3.16)

# 指定工程 SDK 配置及默认配置路径。
set(SDKCONFIG "${CMAKE_CURRENT_LIST_DIR}/configs/sdkconfig")
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/configs/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
include("${CMAKE_CURRENT_LIST_DIR}/configs/cmake/idf_path_compat.cmake")
# 仅构建应用入口及其依赖组件。
idf_build_set_property(MINIMAL_BUILD ON)
project(esp32_chat_bridge)
