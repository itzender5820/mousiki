set(TEST_COMMON_INCLUDE
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/tests"
  "${MINIAUDIO_DIR}"
  "${KISSFFT_DIR}"
)

function(mousiki_add_test target)
  add_executable(${target} ${ARGN})
  target_include_directories(${target} PRIVATE ${TEST_COMMON_INCLUDE})
  target_compile_options(${target} PRIVATE -Wall -Wextra)
  target_link_libraries(${target} PRIVATE Threads::Threads CURL::libcurl ZLIB::ZLIB)
  if(ANDROID)
    target_compile_definitions(${target} PRIVATE MUISC_PLATFORM_ANDROID=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_OPENSL=1)
    target_link_libraries(${target} PRIVATE OpenSLES log android)
  elseif(APPLE)
    target_compile_definitions(${target} PRIVATE MUISC_PLATFORM_MACOS=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_COREAUDIO=1)
    target_link_libraries(${target} PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation" "-framework AudioUnit")
  elseif(UNIX AND NOT APPLE)
    target_compile_definitions(${target} PRIVATE MUISC_PLATFORM_LINUX=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_PULSEAUDIO=1 MA_ENABLE_ALSA=1)
    target_link_libraries(${target} PRIVATE dl m)
  endif()
  add_test(NAME ${target} COMMAND ${target})
endfunction()

mousiki_add_test(test_config_toml
  unit/test_config_toml.cpp
  "${CMAKE_SOURCE_DIR}/src/common/settings.cpp"
)

mousiki_add_test(test_quickstart_xdg
  unit/test_quickstart_xdg.cpp
  "${CMAKE_SOURCE_DIR}/src/backend/cache_management/quickstart_cache.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/cache_management/cache_manager.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/snapshot/snapshot.cpp"
)

mousiki_add_test(test_audio_queue
  unit/test_audio_queue.cpp
  "${CMAKE_SOURCE_DIR}/src/backend/audio_pipeline/audio_backend.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/audio_pipeline/miniaudio_impl.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/audio_pipeline/native_duration.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/audio_pipeline/player.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/online_music/local_source.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/logging/console_log.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/process_util.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/progress_bar/waveform.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/visualizer/fft_visualizer.cpp"
  "${KISSFFT_DIR}/kiss_fft.c"
  "${KISSFFT_DIR}/kiss_fftr.c"
)

mousiki_add_test(test_ui_unicode_lyrics
  unit/test_ui_unicode_lyrics.cpp
  "${CMAKE_SOURCE_DIR}/src/backend/lyrics/lyrics_fetcher.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/lyrics/ttml_sync.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/networking/http_client.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/ligature_handling/indic_handler.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/logging/console_log.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/settings.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/text_sanitizer/text_sanitizer.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/artworks/disk_art.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/terminal_ui/lyrics_renderer.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/terminal_ui/terminal_ui.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/visualizer/sphere_visualizer.cpp"
)

mousiki_add_test(test_decode_and_process
  integration/test_decode_and_process.cpp
  "${CMAKE_SOURCE_DIR}/src/backend/audio_pipeline/miniaudio_impl.cpp"
  "${CMAKE_SOURCE_DIR}/src/backend/metadata_probe/metadata_probe.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/logging/console_log.cpp"
  "${CMAKE_SOURCE_DIR}/src/common/process_util.cpp"
  "${CMAKE_SOURCE_DIR}/src/frontend/progress_bar/waveform.cpp"
)

set(APP_CORE_SOURCES ${MUISC_SOURCES})
list(FILTER APP_CORE_SOURCES EXCLUDE REGEX ".*/src/main\\.cpp$")
add_executable(test_ki_extreme
  integration/test_ki_extreme.cpp
  ${APP_CORE_SOURCES}
  ${KISSFFT_SOURCES}
)
target_include_directories(test_ki_extreme PRIVATE ${TEST_COMMON_INCLUDE})
target_compile_options(test_ki_extreme PRIVATE -Wall -Wextra)
target_compile_definitions(test_ki_extreme PRIVATE MOUSIKI_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_ki_extreme PRIVATE Threads::Threads CURL::libcurl ZLIB::ZLIB)
if(ANDROID)
  target_compile_definitions(test_ki_extreme PRIVATE MUISC_PLATFORM_ANDROID=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_OPENSL=1)
  target_link_libraries(test_ki_extreme PRIVATE OpenSLES log android)
elseif(APPLE)
  target_compile_definitions(test_ki_extreme PRIVATE MUISC_PLATFORM_MACOS=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_COREAUDIO=1)
  target_link_libraries(test_ki_extreme PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation" "-framework AudioUnit")
elseif(UNIX AND NOT APPLE)
  target_compile_definitions(test_ki_extreme PRIVATE MUISC_PLATFORM_LINUX=1 MA_ENABLE_ONLY_SPECIFIC_BACKENDS=1 MA_ENABLE_PULSEAUDIO=1 MA_ENABLE_ALSA=1)
  target_link_libraries(test_ki_extreme PRIVATE dl m)
endif()

foreach(ki_test
  test_ki15_thread_lifecycle_and_reaping
  test_ki07_settings_dirty_and_rollback
  test_ki11_https_enforcement
  test_ki17_cache_path_isolation
  test_ki08_hotkey_defaults_parity
  test_ki19_xdg_resolution_matrix
  test_ki13_streaming_pcm_overshoot
  test_ki14_row_meta_cache_scale
  test_ki12_error_code_coverage
  test_housekeeping_and_regressions
)
  add_test(NAME ${ki_test} COMMAND test_ki_extreme ${ki_test})
  set_tests_properties(${ki_test} PROPERTIES TIMEOUT 120)
endforeach()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME test_pty_edge_cases
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/pty/test_pty_edge_cases.py" $<TARGET_FILE:mousiki>
  )
  set_tests_properties(test_pty_edge_cases PROPERTIES TIMEOUT 90)
endif()
