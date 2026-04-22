check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/satellite-mobility-examples-test-suite.cc
        )
endif()

build_lib(
    LIBNAME satellite-mobility
    SOURCE_FILES model/satellite-mobility.cc
                 helper/satellite-mobility-helper.cc
                 model/vector-extensions.cc
                 model/iers-data.cc
                 model/julian-date.cc
                 model/satellite.cc
                 model/satellite-position-helper.cc
                 model/satellite-position-mobility-model.cc
                 model/Doppler.cc

    HEADER_FILES model/satellite-mobility.h
                 helper/satellite-mobility-helper.h
                 model/vector-extensions.h
                 model/iers-data.h
                 model/julian-date.h
                 model/satellite.h
                 model/satellite-position-helper.h
                 model/satellite-position-mobility-model.h
                 model/Doppler.h

    LIBRARIES_TO_LINK 
                 ${libcore}
                 ${libmobility}
    TEST_SOURCES test/satellite-mobility-test-suite.cc
                 ${examples_as_tests_sources}
)

