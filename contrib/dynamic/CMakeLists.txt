check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/dynamic-examples-test-suite.cc
        )
endif()

build_lib(
    LIBNAME dynamic
    SOURCE_FILES helper/dynamic-helper.cc
                 model/dynamic.cc
                 model/graph.cc
                 model/visible.cc
                 model/ground-station.cc
                 model/TLE.cc
    HEADER_FILES helper/dynamic-helper.h
                 model/dynamic.h
                 model/visible.h
                 model/graph.h
                 model/ground-station.h
                 model/TLE.h
    LIBRARIES_TO_LINK ${libcore}
                 ${libmobility}
                 ${libmpi}
                 ${libnetwork}
                 ${libpoint-to-point}
                 ${libsatellite-mobility}
    TEST_SOURCES test/dynamic-test-suite.cc
                 ${examples_as_tests_sources}
)

