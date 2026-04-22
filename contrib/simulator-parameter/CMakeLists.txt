check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/simulator-parameter-examples-test-suite.cc
        )
endif()

build_lib(
    LIBNAME simulator-parameter
    SOURCE_FILES model/simulator-parameter.cc
                 model/user-parameter.cc
                 model/topology-parameter.cc
                 model/policy-parameter.cc
                 model/business-parameter.cc
                 model/gateway-parameter.cc
                 helper/simulator-parameter-helper.cc
    HEADER_FILES model/simulator-parameter.h
                 model/user-parameter.h
                 model/topology-parameter.h
                 model/policy-parameter.h
                 model/business-parameter.h
                 model/gateway-parameter.h
                 helper/simulator-parameter-helper.h
    LIBRARIES_TO_LINK ${libcore}
    TEST_SOURCES test/simulator-parameter-test-suite.cc
                 ${examples_as_tests_sources}
)

