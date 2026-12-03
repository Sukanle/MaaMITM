set(WCAS_SOURCES
    src/wcas_client.cpp
    src/wcas_client.h
    src/wcas_controller.cpp
    src/wcas_controller.h)

add_library(wcas_maa_controller MODULE
    src/plugin.cpp
    ${WCAS_SOURCES})

target_compile_features(wcas_maa_controller PRIVATE cxx_std_20)
target_compile_definitions(wcas_maa_controller PRIVATE MAA_PLUGIN_EXPORTS)
target_link_libraries(wcas_maa_controller PRIVATE MaaFramework::MaaFramework)
if(UNIX AND NOT APPLE)
    target_link_libraries(wcas_maa_controller PRIVATE rt)
endif()

if(MAAEXCTRL_BUILD_WCAS_CLI)
    add_executable(wcas_maa_adapter
        src/main.cpp
        ${WCAS_SOURCES})

    target_compile_features(wcas_maa_adapter PRIVATE cxx_std_20)
    target_link_libraries(wcas_maa_adapter PRIVATE MaaFramework::MaaFramework)
    if(UNIX AND NOT APPLE)
        target_link_libraries(wcas_maa_adapter PRIVATE rt)
    endif()

    find_package(Boost CONFIG COMPONENTS program_options QUIET)
    if(Boost_program_options_FOUND)
        target_link_libraries(wcas_maa_adapter PRIVATE Boost::program_options)
        target_compile_definitions(wcas_maa_adapter PRIVATE WCAS_MAA_HAVE_BOOST_PROGRAM_OPTIONS=1)
        message(STATUS "wcas_maa_adapter: using Boost.Program_options for CLI parsing")
    else()
        message(STATUS "wcas_maa_adapter: Boost.Program_options not found; using built-in CLI parser")
    endif()
endif()

foreach(target wcas_maa_controller wcas_maa_adapter)
    if(TARGET ${target})
        if(MSVC)
            target_compile_options(${target} PRIVATE "/WX-")
        else()
            target_compile_options(${target} PRIVATE -Wno-error)
        endif()
    endif()
endforeach()

install(TARGETS wcas_maa_controller
    LIBRARY DESTINATION controllers
    RUNTIME DESTINATION controllers)
install(FILES interface.wcas.example.json DESTINATION controllers)
