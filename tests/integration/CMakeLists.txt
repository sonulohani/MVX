mvx_add_test(tst_engine GPU SOURCES tst_engine.cpp LINK MVX::Engine mvx_consumer_extension)
target_include_directories(tst_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
