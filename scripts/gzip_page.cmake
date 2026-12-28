function(embed_gzip_page target page)
    idf_build_get_property(python PYTHON)
    set(script "${PROJECT_DIR}/scripts/gzip_page.py")
    get_filename_component(name "${page}" NAME)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/${name}.gz")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${python}" "${script}" "${output}" "${page}" ${ARGN}
        DEPENDS "${script}" "${page}" ${ARGN}
        VERBATIM)
    target_add_binary_data(${target} "${output}" BINARY)
endfunction()
