# ESP-IDF v5.5.6 链接片段路径兼容处理。
# 上游函数的 spaces2list 会拆分含空格的 SDK 路径，导致蓝牙链接失败。
# 工程内覆盖路径收集函数，保留 CMake 分号列表和完整绝对路径。
if(IDF_PATH MATCHES " ")
    function(__ldgen_add_fragment_files fragment_files)
        set(_fragment_files "")
        foreach(fragment_file IN LISTS fragment_files)
            get_filename_component(abs_path "${fragment_file}" ABSOLUTE)
            list(APPEND _fragment_files "${abs_path}")
        endforeach()
        idf_build_set_property(__LDGEN_FRAGMENT_FILES "${_fragment_files}" APPEND)
    endfunction()
endif()
