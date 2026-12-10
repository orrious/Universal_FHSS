cmake_minimum_required(VERSION 3.16)
project(UniversalFhss VERSION 0.1.0 LANGUAGES CXX)

add_library(UniversalFhss
    src/UniversalFhss/SharedFhss.cpp
    src/UniversalFhss/LongFrame.cpp
)
target_include_directories(UniversalFhss PUBLIC src)
target_compile_features(UniversalFhss PUBLIC cxx_std_11)

include(CTest)
if(BUILD_TESTING)
    find_package(OpenSSL REQUIRED)
    add_executable(test_schedule tests/test_schedule.cpp)
    target_link_libraries(test_schedule PRIVATE UniversalFhss)
    add_test(NAME schedule COMMAND test_schedule)

    add_executable(test_long_frame tests/test_long_frame.cpp)
    target_link_libraries(test_long_frame PRIVATE UniversalFhss OpenSSL::Crypto)
    add_test(NAME long_frame COMMAND test_long_frame)
endif()
