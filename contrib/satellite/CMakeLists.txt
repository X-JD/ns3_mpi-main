check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/satellite-examples-test-suite.cc
        )
endif()

build_lib(
    LIBNAME satellite
    SOURCE_FILES model/satellite-device.cc
                 model/ground-device.cc
                 model/flowtable.cc
                 model/timeslottable.cc
                 model/my-routing-protocol.cc
                 model/dijkstra-calculator.cc
                 model/flowid-header.cc
                 helper/satellite-helper.cc
                 helper/ground-helper.cc
                 helper/my-routing-protocol-helper.cc

    HEADER_FILES model/satellite-device.h
                 model/ground-device.h
                 model/satellite-interface.h
                 model/actions.h
                 model/flowtable.h
                 model/timeslottable.h
                 model/my-routing-protocol.h
                 model/NOCC-calculator.h
                 model/dijkstra-calculator.h
                 model/flowid-header.h
                 helper/satellite-helper.h
                 helper/ground-helper.h
                 helper/my-routing-protocol-helper.h
    LIBRARIES_TO_LINK ${libcore}
                      ${libbridge}
                      ${libdynamic}
                      ${libnetwork}
                      ${libinternet}
    TEST_SOURCES test/satellite-test-suite.cc
                 ${examples_as_tests_sources}
)

