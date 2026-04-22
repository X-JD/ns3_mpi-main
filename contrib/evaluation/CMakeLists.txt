check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        )
endif()

build_lib(
    LIBNAME evaluation
    SOURCE_FILES model/evaluation.cc
                 model/network-capacity-evaluator.cc
                 model/network-complexity-evaluator.cc
                 model/network-elasticity-evaluator.cc
                 model/network-resilience-evaluator.cc
                 model/service-contribution-evaluator.cc
                 helper/network-elasticity-helper.cc
                 helper/network-capacity-helper.cc
                 helper/network-complexity-helper.cc
                 helper/evaluation-helper.cc

    HEADER_FILES model/evaluation.h
                 model/network-capacity-evaluator.h
                 model/network-complexity-evaluator.h
                 model/network-elasticity-evaluator.h
                 model/network-resilience-evaluator.h
                 model/service-contribution-evaluator.h
                 helper/network-elasticity-helper.h
                 helper/network-capacity-helper.h
                 helper/network-complexity-helper.h
                 helper/evaluation-helper.h

    LIBRARIES_TO_LINK ${libcore}
                      ${libnetwork}
                      ${libpoint-to-point}
                      ${libmanager}

    TEST_SOURCES test/evaluation-test-suite.cc
                 ${examples_as_tests_sources}
)
