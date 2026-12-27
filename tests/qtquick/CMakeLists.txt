mvx_add_test(tst_qtquick_session SOURCES tst_session.cpp LINK MVX::QtQuick Qt6::GuiPrivate)
mvx_add_test(tst_qtquick GPU SOURCES tst_qtquick.cpp LINK MVX::QtQuick MVX::Volume MVX::Imaging MVX::Engine Qt6::GuiPrivate)
# The same picks on a high-DPI screen: item coordinates are converted to device pixels.
if(TARGET tst_qtquick)
    add_test(NAME tst_qtquick_highdpi
        COMMAND tst_qtquick sceneWindowPicksOnTheGpu sceneWindowAnswersDetailedHoverAndCancelledPicks)
    set_tests_properties(tst_qtquick_highdpi PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=2" LABELS gpu)
endif()

if(TARGET mvx_segmentation)
    mvx_add_test(tst_qtquick_segmentation GPU SOURCES tst_qtquick_segmentation.cpp LINK MVX::QtQuick Qt6::GuiPrivate)
    if(TARGET tst_qtquick_segmentation)
        add_test(NAME tst_qtquick_segmentation_highdpi COMMAND tst_qtquick_segmentation)
        set_tests_properties(tst_qtquick_segmentation_highdpi PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=2" LABELS gpu)
    endif()
endif()
