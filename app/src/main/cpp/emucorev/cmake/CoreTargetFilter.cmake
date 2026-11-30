function(emucorev_filter_vita3k_target target_name vendor_dir core_dir)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "Missing Vita3K native target: ${target_name}")
    endif()

    if(TARGET config)
        target_include_directories(config PRIVATE "${core_dir}/renderer/include")
    endif()

    if(TARGET ime)
        target_include_directories(ime PUBLIC
            "${core_dir}/mem/include"
            "${core_dir}/util/include"
            "${core_dir}/lang/include"
            "${core_dir}/compat/include"
        )
    endif()
endfunction()
