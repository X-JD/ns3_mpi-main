build_lib_example(
    NAME satellite-example
    SOURCE_FILES satellite-example.cc
    LIBRARIES_TO_LINK ${libsatellite}
                      ${libapplications}
)

