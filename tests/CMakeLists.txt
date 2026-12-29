# Include with add_subdirectory(tests) after defining dugite::dugite and enabling CTest.
find_package(Threads REQUIRED)
add_executable(dugite_tests main.cpp helpers.cpp challenge.cpp)
option(DUGITE_TEST_UNITY "Group test sources for faster builds" ON)
set_target_properties(dugite_tests PROPERTIES UNITY_BUILD ${DUGITE_TEST_UNITY} UNITY_BUILD_BATCH_SIZE 8)
set_source_files_properties(challenge.cpp native/cleanup.cpp fast/git-process.cpp slow/git-process.cpp
  PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
target_compile_features(dugite_tests PRIVATE cxx_std_20)
target_link_libraries(dugite_tests PRIVATE dugite::dugite Threads::Threads)
if(WIN32)
  target_link_libraries(dugite_tests PRIVATE ws2_32)
  # Unity batches can place windows.h before any other test source.
  target_compile_definitions(dugite_tests PRIVATE NOMINMAX)
endif()
if(MSVC)
  target_compile_options(dugite_tests PRIVATE /utf-8)
endif()

foreach(suite fast slow external native)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${suite}/*.cpp")
  foreach(source IN LISTS sources)
    target_sources(dugite_tests PRIVATE "${source}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(STRINGS "${source}" cases REGEX "^TEST\\([a-z0-9_]+\\)")
    foreach(line IN LISTS cases)
      string(REGEX MATCH "[a-z0-9_]+" id "${line}")
      if((id MATCHES "^win_" AND NOT WIN32) OR (id MATCHES "^posix_" AND WIN32))
        continue()
      endif()
      add_test(NAME ${suite}.${id} COMMAND dugite_tests ${id})
      set_tests_properties(${suite}.${id} PROPERTIES LABELS ${suite}
        TIMEOUT 120 SKIP_RETURN_CODE 77 ENVIRONMENT "LC_ALL=C;LANGUAGE=C")
    endforeach()
  endforeach()
endforeach()
set_tests_properties(slow.large_diff PROPERTIES RUN_SERIAL TRUE TIMEOUT 600)
set_property(TEST native.archive_path_discovery APPEND PROPERTY ENVIRONMENT
  "DUGITE_EMBEDDED_GIT=app.asar/git" "LOCAL_GIT_DIRECTORY=" "GIT_EXEC_PATH=custom-helpers")
add_test(NAME native.installed_consumer COMMAND "${CMAKE_COMMAND}"
  "-Ddatadir=${CMAKE_INSTALL_DATADIR}"
  "-Dexpected=${PROJECT_VERSION}" "-Dfull_version=${dugite_version}"
  "-Dparent=${CMAKE_BINARY_DIR}" "-Dsource=${CMAKE_CURRENT_SOURCE_DIR}"
  "-Dwork=${CMAKE_CURRENT_BINARY_DIR}/consumer-$<CONFIG>"
  "-Dconfig=$<CONFIG>" "-Dgenerator=${CMAKE_GENERATOR}"
  "-Dplatform=${CMAKE_GENERATOR_PLATFORM}" "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}"
  "-Dcompiler=${CMAKE_CXX_COMPILER}" -P "${CMAKE_CURRENT_SOURCE_DIR}/install.cmake")
set_tests_properties(native.installed_consumer PROPERTIES LABELS native TIMEOUT 300)

function(bundle_failure name target expected)
  add_test(NAME native.${name} COMMAND "${CMAKE_COMMAND}"
    "-Dinstaller=${CMAKE_CURRENT_SOURCE_DIR}/../cmake/install-git.cmake"
    "-Dwork=${CMAKE_CURRENT_BINARY_DIR}/${name}" "-Dtarget=${target}"
    "-Dexpected=${expected}" -P "${CMAKE_CURRENT_SOURCE_DIR}/bundle-failure.cmake")
  set_tests_properties(native.${name} PROPERTIES LABELS native TIMEOUT 30)
endfunction()
bundle_failure(corrupt_bundle linux-x64 "[Cc]hecksum|SHA-?256")
bundle_failure(unsupported_bundle linux-unknown "[Uu]nsupported|[Nn]o embedded Git")
foreach(mode checksum traversal unmanaged)
  add_test(NAME native.installer_${mode} COMMAND "${CMAKE_COMMAND}" "-Dmode=${mode}"
    "-Dinstaller=${CMAKE_CURRENT_SOURCE_DIR}/../cmake/install-git.cmake"
    "-Dwork=${CMAKE_CURRENT_BINARY_DIR}/installer-${mode}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/installer-safety.cmake")
  set_tests_properties(native.installer_${mode} PROPERTIES LABELS native TIMEOUT 30)
endforeach()
add_test(NAME native.repair_bundle COMMAND "${CMAKE_COMMAND}"
  "-Dinstaller=${CMAKE_CURRENT_SOURCE_DIR}/../cmake/install-git.cmake"
  "-Dwork=${CMAKE_CURRENT_BINARY_DIR}/repair" -P "${CMAKE_CURRENT_SOURCE_DIR}/repair.cmake")
set_tests_properties(native.repair_bundle PROPERTIES LABELS native TIMEOUT 30)
