file(GLOB examples_sources *.cc)

foreach(source ${examples_sources})
    get_filename_component(name ${source} NAME_WE)
    build_lib_example(
        NAME ${name}
        SOURCE_FILES ${source}
        LIBRARIES_TO_LINK
            ${libospf}
            ${libflow-monitor}
    )
endforeach()
