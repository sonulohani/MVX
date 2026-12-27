function(mvx_add_picking_test name)
    mvx_add_test(${name} GPU SOURCES ${name}.cpp LINK ${ARGN})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common ${CMAKE_CURRENT_SOURCE_DIR})
endfunction()

mvx_add_picking_test(tst_mesh_picking MVX::Engine)
mvx_add_picking_test(tst_picking_system MVX::Picking Vulkan::Vulkan)
mvx_add_picking_test(tst_volume_picking MVX::Volume MVX::Engine)
mvx_add_picking_test(tst_csg_picking MVX::Csg MVX::Engine MVX::Picking)
