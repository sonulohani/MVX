cmake_minimum_required(VERSION 3.25)
project(mvx_package_consumer LANGUAGES CXX)

# Uses only the installed package: find_package(MVX) and the exported MVX:: targets.
find_package(MVX ${MVX_VERSION} REQUIRED COMPONENTS Core Geometry Scene Imaging Medical)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE MVX::Core MVX::Geometry MVX::Scene MVX::Imaging MVX::Medical)
target_compile_features(consumer PRIVATE cxx_std_20)
