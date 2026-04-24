check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

# set(examples_as_tests_sources)
# if(${ENABLE_EXAMPLES})
#     set(examples_as_tests_sources
#         #test/manager-examples-test-suite.cc
#         )
# endif()

build_lib(
    LIBNAME manager
        SOURCE_FILES model/manager.cc
                     model/global-vars.cc
                     model/my-udp-client.cc
                     model/my-udp-server.cc
                     model/my-udp-trace-client.cc
                     helper/my-udp-client-server-helper.cc
                     helper/manager-helper.cc
                     helper/user-manager-helper.cc
                     helper/satellite-manager-helper.cc
                     helper/nocc-manager-helper.cc
                     helper/business-manager-helper.cc
                     helper/ospf-probe-helper.cc
                     helper/ospf-readonly-bridge-helper.cc
                     model/algorithm-data-structs.cc
                     model/statistics-collector.cc
                     model/interface.cc
                     
        HEADER_FILES model/manager.h
                     helper/manager-helper.h
                     helper/user-manager-helper.h
                     helper/satellite-manager-helper.h
                     helper/nocc-manager-helper.h
                     helper/my-udp-client-server-helper.h
                     helper/business-manager-helper.h
                     helper/ospf-probe-helper.h
                     helper/ospf-readonly-bridge-helper.h
                     model/my-udp-client.h
                     model/my-udp-server.h
                     model/my-udp-trace-client.h
                     model/algorithm-interface.h
                     model/algorithm-data-structs.h
                     model/statistics-collector.h
                     model/parameter-config.h
                     model/interface.h
        LIBRARIES_TO_LINK ${libcore}
                          ${libapplication}
                          ${libinternet}
                          ${libmobility}
                          ${libsatellite-network}
                          ${libnetwork}
                          ${libdynamic}
                          ${libpoint-to-point}
                          ${libospf}
                          ${libnrm}
    TEST_SOURCES test/manager-test-suite.cc
                 ${examples_as_tests_sources}
)
