check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

# Add include directory for nlohmann/json
include_directories(include) # Assumes nlohmann/json.hpp is in contrib/nrm/include/nlohmann/

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/nrm-examples-test-suite.cc
        )
endif()

set(module_name nrm)

set(${module_name}_SOURCES
    model/nrm-data-structs.cc
    helper/nrm-tcp-client.cc
    helper/nrm-tcp-server.cc
)

set(${module_name}_HEADERS
    model/nrm-data-structs.h
    helper/nrm-tcp-client.h
    helper/nrm-tcp-server.h
)

build_lib(
    LIBNAME ${module_name}
    SOURCE_FILES ${${module_name}_SOURCES}
    HEADER_FILES ${${module_name}_HEADERS}
    LIBRARIES_TO_LINK ${libcore}
                      ${libnetwork}
                      ${libinternet}
                      ${libapplications}
    TEST_SOURCES
        ${examples_as_tests_sources}
) 