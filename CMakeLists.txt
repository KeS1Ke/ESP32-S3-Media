cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(esp32_s3_media)

# esp-sr 2.0.1 puts unquoted "-L <path>" items in its link interface, which
# breaks workspace paths containing spaces. Normalize the generated target
# after component registration; managed_components stays upstream/unmodified.
idf_component_get_property(s3media_sr_target espressif__esp-sr COMPONENT_LIB)
foreach(s3media_link_property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
    get_target_property(s3media_sr_links ${s3media_sr_target} ${s3media_link_property})
    if(s3media_sr_links)
        set(s3media_sr_fixed_links "")
        foreach(s3media_link IN LISTS s3media_sr_links)
            if(s3media_link MATCHES "^-L +(.+)$")
                target_link_directories(${s3media_sr_target} INTERFACE "${CMAKE_MATCH_1}")
            else()
                list(APPEND s3media_sr_fixed_links "${s3media_link}")
            endif()
        endforeach()
        set_property(TARGET ${s3media_sr_target} PROPERTY ${s3media_link_property} "${s3media_sr_fixed_links}")
    endif()
endforeach()
