cmake_minimum_required(VERSION 3.16)
project(QtLibrarySystem LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql)

add_executable(qt-library-system
    src/main.cpp
    src/database.cpp
    src/database.h
    src/pages.h
    src/accounts/page.cpp
    src/catalog/page.cpp
    src/loans/page.cpp
    src/loans/loans.h
    src/loans/operations.cpp
    src/loans/practice.cpp
    src/loans/admin.cpp
    src/services/page.cpp
)

target_compile_features(qt-library-system PRIVATE cxx_std_17)
target_link_libraries(qt-library-system PRIVATE Qt6::Widgets Qt6::Sql)

if(MSVC)
    target_compile_options(qt-library-system PRIVATE /utf-8)
endif()

qt_add_resources(qt-library-system library_schema
    PREFIX "/"
    FILES database/schema.sql
)
