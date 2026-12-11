mvx_add_test(tst_imaging SOURCES tst_imaging.cpp LINK MVX::Imaging)
target_compile_definitions(tst_imaging PRIVATE MVX_TEST_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../examples/assets")
mvx_add_test(tst_bricks SOURCES tst_bricks.cpp LINK MVX::Imaging)
