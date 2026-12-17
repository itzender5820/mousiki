# Unit tests for mousiki core logic
# Run with: cmake -DBUILD_TESTS=ON -B build && cmake --build build --target mousiki_tests

option(BUILD_TESTS "Build unit tests" OFF)

if(BUILD_TESTS)
    # Fetch Catch2 (header-only)
    include(FetchContent)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.5.3
    )
    FetchContent_MakeAvailable(Catch2)

    # Build a test library from the actual source files
    file(GLOB MUISKI_SOURCES
        "${CMAKE_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_SOURCE_DIR}/third_party/kissfft/*.c"
    )
    
    # Remove main.cpp from test build (it has main())
    list(REMOVE_ITEM MUISKI_SOURCES "${CMAKE_SOURCE_DIR}/src/main.cpp")
    
    add_library(mousiki_testlib OBJECT ${MUISKI_SOURCES})
    target_include_directories(mousiki_testlib PUBLIC
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/third_party
        ${CMAKE_SOURCE_DIR}/third_party/kissfft
    )
    
    # Platform-specific compile definitions
    if(WIN32)
        target_compile_definitions(mousiki_testlib PUBLIC MUISC_PLATFORM_WINDOWS=1)
    elseif(APPLE)
        target_compile_definitions(mousiki_testlib PUBLIC MUISC_PLATFORM_MACOS=1)
    elseif(ANDROID)
        target_compile_definitions(mousiki_testlib PUBLIC MUISC_PLATFORM_ANDROID=1)
    else()
        target_compile_definitions(mousiki_testlib PUBLIC MUISC_PLATFORM_LINUX=1)
    endif()
    
    target_compile_options(mousiki_testlib PUBLIC -Wno-deprecated-declarations)

    add_executable(mousiki_tests
        test_settings.cpp
        test_util.cpp
    )
    target_link_libraries(mousiki_tests PRIVATE Catch2::Catch2WithMain mousiki_testlib)
    target_link_libraries(mousiki_tests PRIVATE CURL::libcurl ZLIB::ZLIB pthread dl m)
    target_include_directories(mousiki_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
    set_target_properties(mousiki_tests PROPERTIES CXX_STANDARD 17)
endif()
