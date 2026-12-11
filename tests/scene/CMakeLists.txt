mvx_add_test(tst_scene SOURCES tst_scene.cpp LINK MVX::Scene)
mvx_add_test(tst_layering SOURCES tst_layering.cpp LINK MVX::Core)
target_compile_definitions(tst_layering PRIVATE MVX_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
