cmake_minimum_required(VERSION 3.16)
project(QtLibrarySystem LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Network)

add_library(catalog-core src/catalog/catalog.h src/catalog/repository.cpp src/catalog/service.cpp)
target_compile_features(catalog-core PUBLIC cxx_std_17)
target_link_libraries(catalog-core PUBLIC Qt6::Sql)
target_include_directories(catalog-core PUBLIC src/catalog)

add_executable(qt-library-system
    src/main.cpp
    src/database.cpp
    src/database.h
    src/pages.h
    src/accounts/authentication.cpp
    src/accounts/authentication.h
    src/accounts/login_page.cpp
    src/accounts/login_page.h
    src/accounts/readers.cpp
    src/accounts/readers.h
    src/accounts/reader_pages.cpp
    src/accounts/reader_pages.h
    src/accounts/page.cpp
    src/catalog/page.cpp
    src/catalog/dialogs.cpp
    src/catalog/dialogs.h
    src/loans/page.cpp
    src/loans/page.h
    src/loans/circulation.cpp
    src/loans/circulation.h
    src/loans/reader_history.cpp
    src/loans/reader_history.h
    src/services/page.cpp
    src/services/page.h
)

target_compile_features(qt-library-system PRIVATE cxx_std_17)
target_link_libraries(qt-library-system PRIVATE Qt6::Widgets Qt6::Sql Qt6::Network catalog-core)

if(MSVC)
    target_compile_options(qt-library-system PRIVATE /utf-8)
    target_compile_options(catalog-core PRIVATE /utf-8)
endif()

qt_add_resources(qt-library-system library_schema
    PREFIX "/"
    FILES database/schema.sql
)

qt_add_resources(qt-library-system library_styles
    PREFIX "/"
    FILES src/workspace.qss
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(catalog-tests tests/catalog_tests.cpp src/database.cpp src/catalog/page.cpp src/catalog/dialogs.cpp)
    set_target_properties(catalog-tests PROPERTIES AUTOMOC ON)
    target_link_libraries(catalog-tests PRIVATE catalog-core Qt6::Widgets Qt6::Test)
    target_include_directories(catalog-tests PRIVATE src)
    if(MSVC)
        target_compile_options(catalog-tests PRIVATE /utf-8)
    endif()
    qt_add_resources(catalog-tests test_schema PREFIX "/" FILES database/schema.sql)
    add_test(NAME catalog COMMAND catalog-tests -platform offscreen -o catalog-test-results.txt,txt)
    set_tests_properties(catalog PROPERTIES TIMEOUT 60)
endif()
