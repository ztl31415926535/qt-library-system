cmake_minimum_required(VERSION 3.16)
project(QtLibrarySystem LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Network)
set(local_schema database/local/schema.sql database/local/reader-book-favorites.sql)

add_library(catalog-core src/catalog/catalog.h src/catalog/repository.cpp src/catalog/service.cpp)
target_compile_features(catalog-core PUBLIC cxx_std_17)
target_link_libraries(catalog-core PUBLIC Qt6::Sql)
target_include_directories(catalog-core PUBLIC src/catalog)

add_library(reader-seed STATIC src/reader/catalog_import.cpp)
target_compile_features(reader-seed PUBLIC cxx_std_17)
target_link_libraries(reader-seed PUBLIC Qt6::Gui Qt6::Sql)

set(reader_manifest "${CMAKE_CURRENT_SOURCE_DIR}/database/reader-books.json")
file(GLOB reader_covers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/reader/covers/*.jpg")
set_source_files_properties("${reader_manifest}" PROPERTIES QT_RESOURCE_ALIAS "books.json")
foreach(cover IN LISTS reader_covers)
    get_filename_component(cover_name "${cover}" NAME)
    set_source_files_properties("${cover}" PROPERTIES QT_RESOURCE_ALIAS "covers/${cover_name}")
endforeach()
file(GLOB classroom_covers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/database/demo/classroom/covers/*.jpg")
foreach(cover IN LISTS classroom_covers)
    get_filename_component(cover_name "${cover}" NAME)
    set_source_files_properties("${cover}" PROPERTIES QT_RESOURCE_ALIAS "classroom/${cover_name}")
endforeach()
qt_add_resources(reader-seed reader_dataset PREFIX "/reader" FILES "${reader_manifest}" ${reader_covers} ${classroom_covers})

add_executable(catalog-import src/reader/import_main.cpp src/database.cpp src/localdatabase.cpp src/import/book_import.cpp src/accounts/authentication.cpp)
target_include_directories(catalog-import PRIVATE src)
target_link_libraries(catalog-import PRIVATE reader-seed Qt6::Network)

add_executable(qt-library-system
    src/main.cpp
    src/localdatabase.cpp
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
    src/accounts/reader_profile.cpp
    src/accounts/reader_identity.cpp
    src/accounts/reader_pages.h
    src/import/book_import.cpp
    src/import/book_import.h
    src/import/import_page.cpp
    src/import/import_page.h
    src/accounts/page.cpp
    src/catalog/page.cpp
    src/catalog/discovery.cpp
    src/reader/catalog_data.cpp
    src/reader/book_card.cpp
    src/reader/book_detail.cpp
    src/reader/favorites.cpp
    src/reader/bookshelf.cpp
    src/reader/loan_actions.cpp
    src/services/return_review.cpp
    src/services/return_gateway.cpp
    src/reader/reader_model.cpp
    src/reader/assistant.cpp
    src/overview/overview.cpp
    src/overview/snapshot.cpp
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
    src/services/service.cpp
    src/services/reader_events.cpp
    src/services/demo_reader_events.cpp
    src/services/reader_event_pages.cpp
    src/services/service.h
    src/shared/circulation_types.h
    src/shared/circulation_support.h
    src/shared/circulation_support.cpp
    src/shared/csv_export.cpp
)

target_include_directories(qt-library-system PRIVATE src)
target_compile_features(qt-library-system PRIVATE cxx_std_17)
target_link_libraries(qt-library-system PRIVATE Qt6::Widgets Qt6::Sql Qt6::Network catalog-core reader-seed)

if(MSVC)
    target_compile_options(qt-library-system PRIVATE /utf-8)
    target_compile_options(catalog-core PRIVATE /utf-8)
    target_compile_options(reader-seed PRIVATE /utf-8)
    target_compile_options(catalog-import PRIVATE /utf-8)
endif()

qt_add_resources(qt-library-system library_schema
    PREFIX "/"
    FILES database/schema.sql ${local_schema} database/demo/books.csv
)

qt_add_resources(qt-library-system library_styles
    PREFIX "/"
    FILES src/workspace.qss src/ui_chevron.png
)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(catalog-tests tests/catalog_tests.cpp src/database.cpp src/localdatabase.cpp
        src/catalog/page.cpp src/catalog/dialogs.cpp src/import/book_import.cpp
        src/accounts/authentication.cpp)
    set_target_properties(catalog-tests PROPERTIES AUTOMOC ON)
    target_link_libraries(catalog-tests PRIVATE catalog-core reader-seed Qt6::Widgets Qt6::Network Qt6::Test)
    target_include_directories(catalog-tests PRIVATE src)
    if(MSVC)
        target_compile_options(catalog-tests PRIVATE /utf-8)
    endif()
    qt_add_resources(catalog-tests test_schema PREFIX "/"
        FILES database/schema.sql ${local_schema} database/demo/books.csv)
    add_test(NAME catalog COMMAND catalog-tests -platform offscreen -o catalog-test-results.txt,txt)
    set_tests_properties(catalog PROPERTIES TIMEOUT 60)
endif()

if(BUILD_TESTING)
    foreach(suite accounts integration reservation_queue return_review)
        add_executable(${suite}-tests tests/${suite}_tests.cpp src/localdatabase.cpp src/accounts/authentication.cpp src/accounts/readers.cpp src/loans/circulation.cpp src/services/service.cpp src/shared/circulation_support.cpp src/import/book_import.cpp)
        target_sources(${suite}-tests PRIVATE src/services/return_review.cpp)
        if(suite STREQUAL "return_review")
            target_sources(return_review-tests PRIVATE src/reader/loan_actions.cpp src/reader/book_card.cpp
                src/reader/bookshelf.cpp src/reader/favorites.cpp src/loans/page.cpp
                src/services/reader_events.cpp src/shared/csv_export.cpp)
        else()
            target_sources(${suite}-tests PRIVATE src/services/return_gateway.cpp)
        endif()
        target_compile_features(${suite}-tests PRIVATE cxx_std_17)
        target_include_directories(${suite}-tests PRIVATE src)
        if(suite STREQUAL "accounts")
            target_sources(accounts-tests PRIVATE src/accounts/reader_identity.cpp)
        endif()
        target_link_libraries(${suite}-tests PRIVATE catalog-core Qt6::Widgets Qt6::Network Qt6::Test)
        set_target_properties(${suite}-tests PROPERTIES AUTOMOC ON)
        if(MSVC)
            target_compile_options(${suite}-tests PRIVATE /utf-8)
        endif()
        qt_add_resources(${suite}-tests ${suite}_schema PREFIX "/"
            FILES ${local_schema} database/demo/books.csv)
        add_test(NAME ${suite} COMMAND ${suite}-tests -platform offscreen -o ${suite}-test-results.txt,txt)
        set_tests_properties(${suite} PROPERTIES TIMEOUT 120)
    endforeach()
    target_sources(integration-tests PRIVATE src/services/reader_events.cpp)
    get_target_property(workspace_sources qt-library-system SOURCES)
    list(REMOVE_ITEM workspace_sources src/main.cpp)
    add_executable(workspace-tests tests/workspace_tests.cpp ${workspace_sources})
    target_include_directories(workspace-tests PRIVATE src)
    target_link_libraries(workspace-tests PRIVATE catalog-core reader-seed Qt6::Widgets Qt6::Network Qt6::Test)
    set_target_properties(workspace-tests PROPERTIES AUTOMOC ON)
    if(MSVC)
        target_compile_options(workspace-tests PRIVATE /utf-8)
    endif()
    add_test(NAME workspace COMMAND workspace-tests -platform offscreen -o workspace-test-results.txt,txt)
    set_tests_properties(workspace PROPERTIES TIMEOUT 120)

    add_executable(import-tests tests/import_tests.cpp src/localdatabase.cpp
        src/accounts/authentication.cpp src/accounts/readers.cpp src/import/book_import.cpp)
    target_include_directories(import-tests PRIVATE src)
    target_link_libraries(import-tests PRIVATE Qt6::Widgets Qt6::Sql Qt6::Network Qt6::Test)
    set_target_properties(import-tests PROPERTIES AUTOMOC ON)
    if(MSVC)
        target_compile_options(import-tests PRIVATE /utf-8)
    endif()
    qt_add_resources(import-tests import_schema PREFIX "/"
        FILES ${local_schema} database/demo/books.csv)
    add_test(NAME import COMMAND import-tests -platform offscreen -o import-test-results.txt,txt)
    set_tests_properties(import PROPERTIES TIMEOUT 120)
endif()

if(BUILD_TESTING)
    add_executable(reader-catalog-tests tests/reader_catalog_tests.cpp
        src/localdatabase.cpp src/import/book_import.cpp src/reader/catalog_data.cpp
        src/reader/favorites.cpp src/shared/circulation_support.cpp src/accounts/authentication.cpp)
    target_include_directories(reader-catalog-tests PRIVATE src)
    target_link_libraries(reader-catalog-tests PRIVATE reader-seed Qt6::Network Qt6::Test catalog-core)
    set_target_properties(reader-catalog-tests PROPERTIES AUTOMOC ON)
    qt_add_resources(reader-catalog-tests reader_test_schema PREFIX "/" FILES ${local_schema})
    add_test(NAME reader-catalog COMMAND reader-catalog-tests -o reader-catalog-test-results.txt,txt)

    add_executable(reader-model-tests tests/reader_model_tests.cpp src/reader/reader_model.cpp)
    target_compile_features(reader-model-tests PRIVATE cxx_std_17)
    target_include_directories(reader-model-tests PRIVATE src)
    target_link_libraries(reader-model-tests PRIVATE Qt6::Sql Qt6::Network Qt6::Test)
    set_target_properties(reader-model-tests PROPERTIES AUTOMOC ON)
    add_test(NAME reader-model COMMAND reader-model-tests -o reader-model-test-results.txt,txt)
    if(MSVC)
        target_compile_options(reader-catalog-tests PRIVATE /utf-8)
        target_compile_options(reader-model-tests PRIVATE /utf-8)
    endif()
    set_tests_properties(reader-catalog reader-model PROPERTIES TIMEOUT 45)
endif()
