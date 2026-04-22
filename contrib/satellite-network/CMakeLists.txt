check_include_file_cxx(stdint.h HAVE_STDINT_H)
if(HAVE_STDINT_H)
    add_definitions(-DHAVE_STDINT_H)
endif()

set(examples_as_tests_sources)
if(${ENABLE_EXAMPLES})
    set(examples_as_tests_sources
        #test/satellite-network-examples-test-suite.cc
        )
endif()

build_lib(
    LIBNAME satellite-network
    SOURCE_FILES    model/point-to-point-laser-net-device.cc
                    model/point-to-point-laser-channel.cc
                    model/point-to-point-laser-remote-channel.cc
                    model/gsl-net-device.cc
                    model/gsl-channel.cc
                    model/ground-station.cc
                    model/downlink-queue.cc
                    helper/gsl-helper.cc
                    helper/point-to-point-laser-helper.cc


    HEADER_FILES    model/point-to-point-laser-net-device.h
                    model/point-to-point-laser-channel.h
                    model/point-to-point-laser-remote-channel.h
                    model/gsl-net-device.h
                    model/gsl-channel.h
                    model/ground-station.h
                    helper/gsl-helper.h
                    helper/point-to-point-laser-helper.h
                    model/downlink-queue.h
                 
    LIBRARIES_TO_LINK ${libcore}
                      ${libapplications}
                      ${libinternet}
                      ${libmobility}
                      ${libpoint-to-point}
                      ${libinternet-apps}
                      ${libmpi}
                      ${libsatellite}

    TEST_SOURCES test/satellite-network-test-suite.cc
                 ${examples_as_tests_sources}
)

