mvx_add_test(tst_volume_cpu SOURCES tst_transfer_function.cpp LINK MVX::Volume)
mvx_add_test(tst_volume GPU SOURCES tst_volume.cpp LINK MVX::Volume MVX::Engine)
target_include_directories(tst_volume PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
