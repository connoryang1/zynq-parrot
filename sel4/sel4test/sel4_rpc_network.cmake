# Build the pinned lwIP core separately from the seL4 measurement carrier.
get_filename_component(network_cmake "${CMAKE_CURRENT_LIST_FILE}" REALPATH)
get_filename_component(network_dir "${network_cmake}" DIRECTORY)
get_filename_component(network_root "${network_dir}/../.." ABSOLUTE)
set(lwip_root "${network_root}/sel4/workloads/vendor/lwip")
set(lwip_port "${network_root}/sel4/workloads/lwip_udp")
set(lwip_core_sources
    core/def.c core/inet_chksum.c core/init.c core/ip.c core/mem.c
    core/memp.c core/netif.c core/pbuf.c core/stats.c core/udp.c
    core/ipv4/ip4.c core/ipv4/ip4_addr.c
)
list(TRANSFORM lwip_core_sources PREPEND "${lwip_root}/src/")
add_library(bp_network_stack STATIC ${lwip_core_sources} "${lwip_port}/workload.c")
target_include_directories(bp_network_stack PUBLIC "${lwip_port}" "${lwip_root}/src/include")
target_compile_options(bp_network_stack PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(bp_network_stack PUBLIC muslc)

if(Sel4testRpcNetworkFixedOnly)
    set_source_files_properties(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/tests/sel4_rpc_network_test.c"
        PROPERTIES COMPILE_DEFINITIONS SEL4_NETWORK_FIXED_ONLY=1
    )
endif()
