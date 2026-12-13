mvx_add_test(tst_qtquick_session SOURCES tst_session.cpp LINK MVX::QtQuick Qt6::GuiPrivate)
mvx_add_test(tst_qtquick GPU SOURCES tst_qtquick.cpp LINK MVX::QtQuick MVX::Volume MVX::Imaging MVX::Engine Qt6::GuiPrivate)
