cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(box3_template)

# esp-sr 2.0.1 puts unquoted "-L <path>" items in its link interface, which
# breaks workspace paths containing spaces. Normalize the generated target
# after component registration; managed_components stays upstream/unmodified.
idf_component_get_property(box3_sr_target espressif__esp-sr COMPONENT_LIB)
foreach(box3_link_property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    get_target_property(box3_sr_links ${box3_sr_target} ${box3_link_property})
    if(box3_sr_links)
        set(box3_sr_fixed_links "")
        foreach(box3_link IN LISTS box3_sr_links)
            if(box3_link MATCHES "^-L +(.+)$")
                target_link_directories(${box3_sr_target} INTERFACE "${CMAKE_MATCH_1}")
            else()
                list(APPEND box3_sr_fixed_links "${box3_link}")
            endif()
        endforeach()
        set_property(TARGET ${box3_sr_target} PROPERTY ${box3_link_property} "${box3_sr_fixed_links}")
    endif()
endforeach()
