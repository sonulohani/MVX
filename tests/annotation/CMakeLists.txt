mvx_add_test(tst_annotation_cpu SOURCES tst_annotation_cpu.cpp LINK MVX::Annotation MVX::Engine)
mvx_add_test(tst_annotation_render GPU SOURCES tst_annotation_render.cpp LINK MVX::Annotation MVX::Engine)
target_include_directories(tst_annotation_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../common)
